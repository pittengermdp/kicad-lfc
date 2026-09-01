/*
 * This program source code file is part of KiCad, a free EDA CAD application.
 *
 * Copyright The KiCad Developers, see AUTHORS.txt for contributors.
 *
 * This program is free software: you can redistribute it and/or modify it
 * under the terms of the GNU General Public License as published by the
 * Free Software Foundation, either version 3 of the License, or (at your
 * option) any later version.
 *
 * This program is distributed in the hope that it will be useful, but
 * WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU
 * General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program.  If not, see <https://www.gnu.org/licenses/>.
 */

// Handler-level proof that WI-1 (symbol-library authoring over IPC) works headlessly: builds a
// HEADLESS_SYMBOL_CONTEXT wrapping a bare LIB_SYMBOL (no SYMBOL_EDIT_FRAME anywhere), wraps it
// in an API_HANDLER_SYMBOL, sends it a CreateItems request containing a pin and a rectangle,
// and checks that both items actually landed on the LIB_SYMBOL. Mirrors
// test_api_handler_pcb.cpp's RefillZones pattern.

#include <memory>

#include <boost/test/unit_test.hpp>

#include <qa_utils/wx_utils/unit_test_utils.h>

#include <api/api_handler_symbol.h>
#include <api/headless_symbol_context.h>
#include <api/api_utils.h>
#include <api/common/commands/editor_commands.pb.h>
#include <api/common/envelope.pb.h>
#include <api/common/types/base_types.pb.h>
#include <api/schematic/schematic_types.pb.h>

#include <base_units.h>
#include <lib_id.h>
#include <lib_symbol.h>
#include <sch_pin.h>
#include <sch_shape.h>
#include <settings/settings_manager.h>


namespace
{

struct API_HANDLER_SYMBOL_FIXTURE
{
    SETTINGS_MANAGER                         m_settingsManager;
    std::shared_ptr<HEADLESS_SYMBOL_CONTEXT> m_context;
    LIB_ID                                   m_symbolId;

    // The context takes ownership of the symbol; the returned raw pointer lets the test
    // inspect it after the handler runs.
    LIB_SYMBOL* loadSymbol()
    {
        m_symbolId = LIB_ID( wxS( "test_lib" ), wxS( "TestSymbol" ) );

        auto symbol = std::make_unique<LIB_SYMBOL>( wxS( "TestSymbol" ) );
        symbol->SetLibId( m_symbolId );

        LIB_SYMBOL* raw = symbol.get();

        m_context = std::make_shared<HEADLESS_SYMBOL_CONTEXT>( std::move( symbol ), m_symbolId,
                                                                &m_settingsManager.Prj(), nullptr );
        return raw;
    }

    kiapi::common::ApiRequest makeCreateItemsRequest( const KIID& aPinId, const KIID& aShapeId ) const
    {
        using namespace kiapi::common;

        // A pin: SCH_PIN's Serialize()/Deserialize() round-trips through the flat
        // kiapi::schematic::types::SchematicPin message.
        kiapi::schematic::types::SchematicPin pinMsg;
        pinMsg.mutable_id()->set_value( aPinId.AsStdString() );
        pinMsg.set_name( "1" );
        pinMsg.set_number( "1" );
        PackVector2( *pinMsg.mutable_position(), VECTOR2I( 0, 0 ), schIUScale );
        PackDistance( *pinMsg.mutable_length(), schIUScale.MilsToIU( 100 ), schIUScale );

        google::protobuf::Any pinAny;
        pinAny.PackFrom( pinMsg );

        // A rectangle graphic shape.
        kiapi::schematic::types::SchematicGraphicShape shapeMsg;
        shapeMsg.mutable_id()->set_value( aShapeId.AsStdString() );

        types::GraphicRectangleAttributes* rect = shapeMsg.mutable_shape()->mutable_rectangle();
        PackVector2( *rect->mutable_top_left(), VECTOR2I( 0, 0 ), schIUScale );
        PackVector2( *rect->mutable_bottom_right(),
                     VECTOR2I( schIUScale.MilsToIU( 100 ), schIUScale.MilsToIU( 100 ) ), schIUScale );

        google::protobuf::Any shapeAny;
        shapeAny.PackFrom( shapeMsg );

        kiapi::common::commands::CreateItems command;
        command.mutable_header()->mutable_document()->set_type( types::DocumentType::DOCTYPE_SYMBOL );
        command.mutable_header()->mutable_document()->mutable_lib_id()->set_library_nickname(
                m_symbolId.GetUniStringLibNickname().ToStdString() );
        command.mutable_header()->mutable_document()->mutable_lib_id()->set_entry_name(
                m_symbolId.GetUniStringLibItemName().ToStdString() );

        command.mutable_items()->Add( std::move( pinAny ) );
        command.mutable_items()->Add( std::move( shapeAny ) );

        kiapi::common::ApiRequest request;
        request.mutable_header()->set_client_name( "kicad.qa" );
        BOOST_REQUIRE( request.mutable_message()->PackFrom( command ) );

        return request;
    }

    SCH_ITEM* findByUuid( LIB_SYMBOL* aSymbol, const KIID& aId ) const
    {
        for( SCH_ITEM& item : aSymbol->GetDrawItems() )
        {
            if( item.m_Uuid == aId )
                return &item;
        }

        return nullptr;
    }
};

} // namespace


BOOST_FIXTURE_TEST_SUITE( ApiHandlerSymbol, API_HANDLER_SYMBOL_FIXTURE )


BOOST_AUTO_TEST_CASE( CreateItemsLandOnSymbol )
{
    LIB_SYMBOL* symbol = loadSymbol();

    // Sanity check: only the mandatory fields exist before the API call.
    const size_t drawItemsBefore = symbol->GetDrawItems().size();

    API_HANDLER_SYMBOL handler( m_context );

    KIID pinId;
    KIID shapeId;
    kiapi::common::ApiRequest request = makeCreateItemsRequest( pinId, shapeId );

    API_RESULT result = handler.Handle( request );

    if( !result.has_value() )
    {
        BOOST_FAIL( "CreateItems returned status " << result.error().status() << ": "
                                                    << result.error().error_message() );
    }

    BOOST_CHECK_EQUAL( result->status().status(), kiapi::common::ApiStatusCode::AS_OK );

    kiapi::common::commands::CreateItemsResponse response;
    BOOST_REQUIRE( result->message().UnpackTo( &response ) );
    BOOST_CHECK_EQUAL( response.status(), kiapi::common::types::ItemRequestStatus::IRS_OK );
    BOOST_CHECK_EQUAL( response.created_items_size(), 2 );

    for( const kiapi::common::commands::ItemCreationResult& created : response.created_items() )
    {
        BOOST_CHECK_EQUAL( created.status().code(),
                           kiapi::common::commands::ItemStatusCode::ISC_OK );
    }

    // The important assertion: the created items actually landed on the LIB_SYMBOL, not
    // discarded or silently misapplied via the schematic-editing commit path.
    SCH_ITEM* pin = findByUuid( symbol, pinId );
    SCH_ITEM* shape = findByUuid( symbol, shapeId );

    BOOST_REQUIRE_MESSAGE( pin, "created pin not found on LIB_SYMBOL" );
    BOOST_CHECK_EQUAL( pin->Type(), SCH_PIN_T );

    BOOST_REQUIRE_MESSAGE( shape, "created rectangle not found on LIB_SYMBOL" );
    BOOST_CHECK_EQUAL( shape->Type(), SCH_SHAPE_T );

    BOOST_CHECK_EQUAL( symbol->GetDrawItems().size(), drawItemsBefore + 2 );
}


BOOST_AUTO_TEST_CASE( DeleteItemRemovesFromSymbol )
{
    LIB_SYMBOL* symbol = loadSymbol();

    API_HANDLER_SYMBOL handler( m_context );

    KIID pinId;
    KIID shapeId;
    kiapi::common::ApiRequest createRequest = makeCreateItemsRequest( pinId, shapeId );

    API_RESULT createResult = handler.Handle( createRequest );
    BOOST_REQUIRE( createResult.has_value() );
    BOOST_REQUIRE( findByUuid( symbol, shapeId ) != nullptr );

    kiapi::common::commands::DeleteItems deleteCommand;
    deleteCommand.mutable_header()->mutable_document()->set_type(
            kiapi::common::types::DocumentType::DOCTYPE_SYMBOL );
    deleteCommand.mutable_header()->mutable_document()->mutable_lib_id()->set_library_nickname(
            m_symbolId.GetUniStringLibNickname().ToStdString() );
    deleteCommand.mutable_header()->mutable_document()->mutable_lib_id()->set_entry_name(
            m_symbolId.GetUniStringLibItemName().ToStdString() );
    deleteCommand.add_item_ids()->set_value( shapeId.AsStdString() );

    kiapi::common::ApiRequest deleteRequest;
    deleteRequest.mutable_header()->set_client_name( "kicad.qa" );
    BOOST_REQUIRE( deleteRequest.mutable_message()->PackFrom( deleteCommand ) );

    API_RESULT deleteResult = handler.Handle( deleteRequest );

    if( !deleteResult.has_value() )
    {
        BOOST_FAIL( "DeleteItems returned status " << deleteResult.error().status() << ": "
                                                    << deleteResult.error().error_message() );
    }

    BOOST_CHECK( findByUuid( symbol, shapeId ) == nullptr );
    BOOST_CHECK( findByUuid( symbol, pinId ) != nullptr );

    // The response has to say so too, and until 9337840a it did not: handleDeleteItems built an
    // ItemDeletionResult on the stack each iteration and never called add_deleted_items(), so a
    // caller deleting forty items received an empty list and an overall OK.  This test asserted on
    // the document and never read the payload, which is why the bug survived to be found by a
    // downstream API consumer instead of here.
    //
    // The overall status deliberately does NOT carry deletion success -- the proto documents that
    // -- so the per-item rows are the only place a partial failure is visible, and a client that
    // does not read them cannot tell a partial delete from a complete one.
    kiapi::common::commands::DeleteItemsResponse deleteResponse;
    BOOST_REQUIRE( deleteResult->message().UnpackTo( &deleteResponse ) );
    BOOST_REQUIRE_EQUAL( deleteResponse.deleted_items_size(), 1 );
    BOOST_CHECK_EQUAL( deleteResponse.deleted_items( 0 ).id().value(), shapeId.AsStdString() );
    BOOST_CHECK_EQUAL( deleteResponse.deleted_items( 0 ).status(),
                       kiapi::common::commands::ItemDeletionStatus::IDS_OK );
}


BOOST_AUTO_TEST_SUITE_END()
