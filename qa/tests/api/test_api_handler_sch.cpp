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

// Handler-level proof that the schematic-editor IPC commands added by WI-2 (hard tier,
// RunSchematicErc), WI-3 (PlaceSymbol), WI-4 (RunAction/selection/ParseAndCreateItemsFromString)
// and WI-5 (hard tier, RunSchematicSim) all work headlessly: builds a HEADLESS_SCH_CONTEXT
// wrapping a real SCHEMATIC loaded from a fixture (no SCH_EDIT_FRAME anywhere), wraps it in an
// API_HANDLER_SCH, and sends it requests directly (no NNG socket involved). Mirrors
// test_api_handler_symbol.cpp (WI-1) and test_api_handler_pcb.cpp's RefillZones pattern.
//
// NOTE: API_HANDLER_SYMBOL (test_api_handler_symbol.cpp) wraps the *symbol library editor*
// context (a bare LIB_SYMBOL) and is a different beast from API_HANDLER_SCH here, which wraps
// the *schematic editor* context (a full SCHEMATIC/sheet hierarchy) -- they cannot share a
// fixture.

#include <memory>

#include <boost/test/unit_test.hpp>

#include <qa_utils/wx_utils/unit_test_utils.h>
#include <schematic_utils/schematic_file_util.h>

#include <api/api_handler_sch.h>
#include <api/api_utils.h>
#include <api/headless_sch_context.h>
#include <api/common/commands/editor_commands.pb.h>
#include <api/common/envelope.pb.h>
#include <api/common/types/base_types.pb.h>
#include <api/schematic/schematic_erc.pb.h>
#include <api/schematic/schematic_simulation.pb.h>
#include <api/schematic/schematic_types.pb.h>

#include <base_units.h>
#include <erc/erc_settings.h>
#include <lib_id.h>
#include <pgm_base.h>
#include <sch_screen.h>
#include <sch_sheet.h>
#include <sch_sheet_path.h>
#include <sch_symbol.h>
#include <schematic.h>
#include <settings/settings_manager.h>


namespace
{

struct API_HANDLER_SCH_FIXTURE
{
    SETTINGS_MANAGER                      m_settingsManager;
    std::unique_ptr<SCHEMATIC>            m_schematic;
    std::shared_ptr<HEADLESS_SCH_CONTEXT> m_context;

    // The context does *not* take ownership of the schematic (unlike HEADLESS_PCB_CONTEXT with
    // BOARD); m_schematic keeps it alive for the lifetime of the fixture.
    SCHEMATIC* loadSchematic( const wxString& aRelPath )
    {
        KI_TEST::LoadSchematic( m_settingsManager, aRelPath, m_schematic );

        SCHEMATIC* sch = m_schematic.get();
        m_context = std::make_shared<HEADLESS_SCH_CONTEXT>( sch, &m_settingsManager.Prj(),
                                                             nullptr );
        return sch;
    }

    kiapi::common::ApiRequest wrap( const google::protobuf::Message& aCommand ) const
    {
        kiapi::common::ApiRequest request;
        request.mutable_header()->set_client_name( "kicad.qa" );
        BOOST_REQUIRE( request.mutable_message()->PackFrom( aCommand ) );
        return request;
    }

    // PlaceSymbol resolves lib_id through PROJECT_SCH::SymbolLibAdapter(), which is backed by
    // Pgm().GetLibraryManager() -- a *process-global* singleton that only knows about whichever
    // project is active on Pgm().GetSettingsManager(), independent of the aProject parameter it
    // is (nominally) given. A fixture-local SETTINGS_MANAGER (as used by loadSchematic() above)
    // is invisible to it, so any test that needs real library resolution has to load through
    // Pgm()'s own settings manager instead.
    SCHEMATIC* loadSchematicWithLibraries( const wxString& aRelPath )
    {
        KI_TEST::LoadSchematic( Pgm().GetSettingsManager(), aRelPath, m_schematic );

        SCHEMATIC* sch = m_schematic.get();
        m_context = std::make_shared<HEADLESS_SCH_CONTEXT>(
                sch, &Pgm().GetSettingsManager().Prj(), nullptr );
        return sch;
    }

    SCH_SYMBOL* findSymbolByUuid( const KIID& aId ) const
    {
        for( SCH_ITEM* item : m_schematic->RootScreen()->Items() )
        {
            if( item->m_Uuid == aId && item->Type() == SCH_SYMBOL_T )
                return static_cast<SCH_SYMBOL*>( item );
        }

        return nullptr;
    }
};

} // namespace


BOOST_FIXTURE_TEST_SUITE( ApiHandlerSch, API_HANDLER_SCH_FIXTURE )


// ---------------------------------------------------------------------------------------------
// WI-2 hard tier: RunSchematicErc
// ---------------------------------------------------------------------------------------------

BOOST_AUTO_TEST_CASE( RunSchematicErcKnownViolation )
{
    // A single no-connect-flagged wire with a label attached -- a single, well-known ERC
    // violation (also exercised, via a narrower hand-picked set of ERC_TESTER methods, by
    // qa/tests/eeschema/erc/test_erc_no_connect.cpp's "NoConnectOnLineWithLabel" case).
    SCHEMATIC* sch = loadSchematic( wxS( "NoConnectOnLineWithLabel" ) );

    // This fixture's symbol library isn't present in this QA environment's library search path
    // (only the no-connect/label condition it's built to test matters here), which would
    // otherwise add an unrelated "lib_symbol_issues" violation to the response and make the
    // count non-deterministic. test_erc_no_connect.cpp silences the same two codes for the same
    // reason.
    sch->ErcSettings().m_ERCSeverities[ERCE_LIB_SYMBOL_ISSUES] = RPT_SEVERITY_IGNORE;
    sch->ErcSettings().m_ERCSeverities[ERCE_LIB_SYMBOL_MISMATCH] = RPT_SEVERITY_IGNORE;

    kiapi::schematic::commands::RunSchematicErc command;
    command.mutable_document()->set_type( kiapi::common::types::DocumentType::DOCTYPE_SCHEMATIC );

    API_HANDLER_SCH           handler( m_context );
    kiapi::common::ApiRequest request = wrap( command );
    API_RESULT                result = handler.Handle( request );

    if( !result.has_value() )
    {
        BOOST_FAIL( "RunSchematicErc returned status " << result.error().status() << ": "
                                                        << result.error().error_message() );
    }

    BOOST_CHECK_EQUAL( result->status().status(), kiapi::common::ApiStatusCode::AS_OK );

    kiapi::schematic::commands::RunSchematicErcResponse response;
    BOOST_REQUIRE( result->message().UnpackTo( &response ) );

    BOOST_TEST_MESSAGE( "RunSchematicErc total_violations = " << response.total_violations() );

    for( const kiapi::schematic::commands::ErcViolation& violation : response.violations() )
    {
        BOOST_TEST_MESSAGE( "  violation type=" << violation.type()
                                                 << " description=" << violation.description() );
    }

    BOOST_CHECK_EQUAL( response.total_violations(), response.violations_size() );

    // Known-violation set: this fixture is built to produce exactly one ERC error -- a label
    // attached to a line carrying a no-connect flag reads as "dangling" because the no-connect
    // suppresses the electrical connection the label would otherwise imply.
    BOOST_REQUIRE_EQUAL( response.total_violations(), 1 );
    BOOST_CHECK_EQUAL( response.violations( 0 ).type(), "label_dangling" );
}


BOOST_AUTO_TEST_CASE( RunSchematicErcWrongDocumentTypeRejected )
{
    loadSchematic( wxS( "NoConnectOnLineWithLabel" ) );

    kiapi::schematic::commands::RunSchematicErc command;
    command.mutable_document()->set_type( kiapi::common::types::DocumentType::DOCTYPE_PCB );

    API_HANDLER_SCH           handler( m_context );
    kiapi::common::ApiRequest request = wrap( command );
    API_RESULT                result = handler.Handle( request );

    BOOST_REQUIRE( !result.has_value() );
    BOOST_CHECK_EQUAL( result.error().status(), kiapi::common::ApiStatusCode::AS_BAD_REQUEST );
}


// ---------------------------------------------------------------------------------------------
// WI-3: PlaceSymbol
// ---------------------------------------------------------------------------------------------

BOOST_AUTO_TEST_CASE( PlaceSymbolResolvesLibSymbolAndPosition )
{
    // TEST_LIB:TEST_SINGLE is a single-unit, single-pin symbol resolvable via this fixture's
    // project-local sym-lib-table (qa/data/eeschema/netlists/test_hier_no_connect/sym-lib-table).
    loadSchematicWithLibraries( wxS( "netlists/test_hier_no_connect/test_hier_no_connect" ) );

    const VECTOR2I requestedPos( schIUScale.MilsToIU( 500 ), schIUScale.MilsToIU( 300 ) );

    kiapi::schematic::types::PlaceSymbol command;
    command.mutable_lib_id()->set_library_nickname( "TEST_LIB" );
    command.mutable_lib_id()->set_entry_name( "TEST_SINGLE" );
    command.set_reference( "U99" );
    PackVector2( *command.mutable_position(), requestedPos, schIUScale );

    API_HANDLER_SCH           handler( m_context );
    kiapi::common::ApiRequest request = wrap( command );
    API_RESULT                result = handler.Handle( request );

    if( !result.has_value() )
    {
        BOOST_FAIL( "PlaceSymbol returned status " << result.error().status() << ": "
                                                    << result.error().error_message() );
    }

    BOOST_CHECK_EQUAL( result->status().status(), kiapi::common::ApiStatusCode::AS_OK );

    kiapi::schematic::types::PlaceSymbolResponse response;
    BOOST_REQUIRE( result->message().UnpackTo( &response ) );

    BOOST_REQUIRE( response.has_placed_symbol() );

    KIID placedId( response.placed_symbol().id().value() );
    SCH_SYMBOL* symbol = findSymbolByUuid( placedId );

    BOOST_REQUIRE_MESSAGE( symbol, "placed symbol not found on the root sheet screen" );

    // The important assertions: the placed SCH_SYMBOL resolves to the right LIB_SYMBOL
    // (reference designator, pin count, lib_id) and lands at *exactly* the requested position.
    BOOST_CHECK_EQUAL( symbol->GetLibId().Format().wx_str(),
                       LIB_ID( wxS( "TEST_LIB" ), wxS( "TEST_SINGLE" ) ).Format().wx_str() );

    BOOST_REQUIRE( symbol->GetLibSymbolRef() );
    BOOST_CHECK_EQUAL( symbol->GetLibPins().size(), 1 );

    SCH_SHEET_PATH firstSheet = m_schematic->Hierarchy().at( 0 );
    BOOST_CHECK_EQUAL( symbol->GetRef( &firstSheet ), wxS( "U99" ) );

    // Regression guard for the schematic-IU unit-conversion bug fixed alongside WI-3: schematic
    // internal units are 1 IU = 100 nm (NOT 1 IU = 1 nm like pcbnew), so a naive UnpackVector2
    // using the wrong scale would land the symbol 100x too far from origin. Assert an *exact*
    // match in nanometres, not just "close".
    BOOST_CHECK_EQUAL( symbol->GetPosition().x, requestedPos.x );
    BOOST_CHECK_EQUAL( symbol->GetPosition().y, requestedPos.y );

    kiapi::common::types::Vector2 roundTripped;
    PackVector2( roundTripped, symbol->GetPosition(), schIUScale );
    BOOST_CHECK_EQUAL( roundTripped.x_nm(), command.position().x_nm() );
    BOOST_CHECK_EQUAL( roundTripped.y_nm(), command.position().y_nm() );
}


BOOST_AUTO_TEST_CASE( PlaceSymbolUnknownLibIdRejected )
{
    loadSchematicWithLibraries( wxS( "netlists/test_hier_no_connect/test_hier_no_connect" ) );

    kiapi::schematic::types::PlaceSymbol command;
    command.mutable_lib_id()->set_library_nickname( "TEST_LIB" );
    command.mutable_lib_id()->set_entry_name( "DOES_NOT_EXIST" );
    PackVector2( *command.mutable_position(), VECTOR2I( 0, 0 ), schIUScale );

    API_HANDLER_SCH           handler( m_context );
    kiapi::common::ApiRequest request = wrap( command );
    API_RESULT                result = handler.Handle( request );

    BOOST_REQUIRE( !result.has_value() );
    BOOST_CHECK_EQUAL( result.error().status(), kiapi::common::ApiStatusCode::AS_BAD_REQUEST );
}


BOOST_AUTO_TEST_CASE( PlaceSymbolInvalidLibIdRejected )
{
    loadSchematicWithLibraries( wxS( "netlists/test_hier_no_connect/test_hier_no_connect" ) );

    // No library_nickname/entry_name at all -- LIB_ID::IsValid() should reject this before any
    // library lookup is attempted.
    kiapi::schematic::types::PlaceSymbol command;
    PackVector2( *command.mutable_position(), VECTOR2I( 0, 0 ), schIUScale );

    API_HANDLER_SCH           handler( m_context );
    kiapi::common::ApiRequest request = wrap( command );
    API_RESULT                result = handler.Handle( request );

    BOOST_REQUIRE( !result.has_value() );
    BOOST_CHECK_EQUAL( result.error().status(), kiapi::common::ApiStatusCode::AS_BAD_REQUEST );
}


// ---------------------------------------------------------------------------------------------
// WI-4: RunAction / selection / ParseAndCreateItemsFromString
// ---------------------------------------------------------------------------------------------

BOOST_AUTO_TEST_CASE( RunActionImmediateOkHeadless )
{
    loadSchematic( wxS( "api_kitchen_sink" ) );

    kiapi::common::commands::RunAction command;
    command.set_action( "common.InteractiveSelection.clear" );

    API_HANDLER_SCH           handler( m_context );
    kiapi::common::ApiRequest request = wrap( command );
    API_RESULT                result = handler.Handle( request );

    if( !result.has_value() )
    {
        BOOST_FAIL( "RunAction returned status " << result.error().status() << ": "
                                                  << result.error().error_message() );
    }

    kiapi::common::commands::RunActionResponse response;
    BOOST_REQUIRE( result->message().UnpackTo( &response ) );
    BOOST_CHECK_EQUAL( response.status(), kiapi::common::commands::RunActionStatus::RAS_OK );
}


BOOST_AUTO_TEST_CASE( RunActionUnknownNameInvalid )
{
    loadSchematic( wxS( "api_kitchen_sink" ) );

    kiapi::common::commands::RunAction command;
    command.set_action( "this.action.does.not.exist" );

    API_HANDLER_SCH           handler( m_context );
    kiapi::common::ApiRequest request = wrap( command );
    API_RESULT                result = handler.Handle( request );

    BOOST_REQUIRE( result.has_value() );

    kiapi::common::commands::RunActionResponse response;
    BOOST_REQUIRE( result->message().UnpackTo( &response ) );
    BOOST_CHECK_EQUAL( response.status(), kiapi::common::commands::RunActionStatus::RAS_INVALID );
}


BOOST_AUTO_TEST_CASE( RunActionInteractiveRejectedHeadless )
{
    loadSchematic( wxS( "api_kitchen_sink" ) );

    // An AF_ACTIVATE action: it would start an interactive tool and then block waiting for
    // canvas input the API can't supply, so it must be rejected in the frameless headless
    // context rather than dispatched.
    kiapi::common::commands::RunAction command;
    command.set_action( "eeschema.SymbolDrawing.placeSymbolPin" );

    API_HANDLER_SCH           handler( m_context );
    kiapi::common::ApiRequest request = wrap( command );
    API_RESULT                result = handler.Handle( request );

    BOOST_REQUIRE( !result.has_value() );
    BOOST_CHECK_EQUAL( result.error().status(), kiapi::common::ApiStatusCode::AS_UNIMPLEMENTED );
}


BOOST_AUTO_TEST_CASE( GetSelectionUnimplementedHeadless )
{
    loadSchematic( wxS( "api_kitchen_sink" ) );

    kiapi::common::commands::GetSelection command;
    command.mutable_header()->mutable_document()->set_type(
            kiapi::common::types::DocumentType::DOCTYPE_SCHEMATIC );

    API_HANDLER_SCH           handler( m_context );
    kiapi::common::ApiRequest request = wrap( command );
    API_RESULT                result = handler.Handle( request );

    BOOST_REQUIRE( !result.has_value() );
    BOOST_CHECK_EQUAL( result.error().status(), kiapi::common::ApiStatusCode::AS_UNIMPLEMENTED );
}


BOOST_AUTO_TEST_CASE( ClearSelectionUnimplementedHeadless )
{
    loadSchematic( wxS( "api_kitchen_sink" ) );

    kiapi::common::commands::ClearSelection command;
    command.mutable_header()->mutable_document()->set_type(
            kiapi::common::types::DocumentType::DOCTYPE_SCHEMATIC );

    API_HANDLER_SCH           handler( m_context );
    kiapi::common::ApiRequest request = wrap( command );
    API_RESULT                result = handler.Handle( request );

    BOOST_REQUIRE( !result.has_value() );
    BOOST_CHECK_EQUAL( result.error().status(), kiapi::common::ApiStatusCode::AS_UNIMPLEMENTED );
}


BOOST_AUTO_TEST_CASE( AddToSelectionUnimplementedHeadless )
{
    loadSchematic( wxS( "api_kitchen_sink" ) );

    kiapi::common::commands::AddToSelection command;
    command.mutable_header()->mutable_document()->set_type(
            kiapi::common::types::DocumentType::DOCTYPE_SCHEMATIC );

    API_HANDLER_SCH           handler( m_context );
    kiapi::common::ApiRequest request = wrap( command );
    API_RESULT                result = handler.Handle( request );

    BOOST_REQUIRE( !result.has_value() );
    BOOST_CHECK_EQUAL( result.error().status(), kiapi::common::ApiStatusCode::AS_UNIMPLEMENTED );
}


BOOST_AUTO_TEST_CASE( RemoveFromSelectionUnimplementedHeadless )
{
    loadSchematic( wxS( "api_kitchen_sink" ) );

    kiapi::common::commands::RemoveFromSelection command;
    command.mutable_header()->mutable_document()->set_type(
            kiapi::common::types::DocumentType::DOCTYPE_SCHEMATIC );

    API_HANDLER_SCH           handler( m_context );
    kiapi::common::ApiRequest request = wrap( command );
    API_RESULT                result = handler.Handle( request );

    BOOST_REQUIRE( !result.has_value() );
    BOOST_CHECK_EQUAL( result.error().status(), kiapi::common::ApiStatusCode::AS_UNIMPLEMENTED );
}


BOOST_AUTO_TEST_CASE( ParseAndCreateItemsFromStringOkHeadless )
{
    loadSchematic( wxS( "api_kitchen_sink" ) );

    kiapi::common::commands::ParseAndCreateItemsFromString command;
    command.mutable_document()->set_type( kiapi::common::types::DocumentType::DOCTYPE_SCHEMATIC );
    command.set_contents( "" );

    API_HANDLER_SCH           handler( m_context );
    kiapi::common::ApiRequest request = wrap( command );
    API_RESULT                result = handler.Handle( request );

    // NOTE: ParseAndCreateItemsFromString is a document-validating stub on both the board and
    // schematic editors today (API_HANDLER_BOARD::handleParseAndCreateItemsFromString is
    // identical) -- it does not yet parse aContents into items. This test proves the WI-4 port
    // preserved that (pre-existing, upstream) behavior rather than regressing it; it is not
    // asserting the stub is a complete implementation.
    if( !result.has_value() )
    {
        BOOST_FAIL( "ParseAndCreateItemsFromString returned status "
                    << result.error().status() << ": " << result.error().error_message() );
    }

    kiapi::common::commands::CreateItemsResponse response;
    BOOST_REQUIRE( result->message().UnpackTo( &response ) );
    BOOST_CHECK_EQUAL( response.created_items_size(), 0 );
}


BOOST_AUTO_TEST_CASE( ParseAndCreateItemsFromStringWrongDocumentRejected )
{
    loadSchematic( wxS( "api_kitchen_sink" ) );

    kiapi::common::commands::ParseAndCreateItemsFromString command;
    command.mutable_document()->set_type( kiapi::common::types::DocumentType::DOCTYPE_PCB );

    API_HANDLER_SCH           handler( m_context );
    kiapi::common::ApiRequest request = wrap( command );
    API_RESULT                result = handler.Handle( request );

    BOOST_REQUIRE( !result.has_value() );
    BOOST_CHECK_EQUAL( result.error().status(), kiapi::common::ApiStatusCode::AS_BAD_REQUEST );
}


// ---------------------------------------------------------------------------------------------
// WI-5 hard tier: RunSchematicSim
// ---------------------------------------------------------------------------------------------

BOOST_AUTO_TEST_CASE( RunSchematicSimTransientProducesVectors )
{
    // KiCad's own cmos_not QA fixture (qa/data/eeschema/spice_netlists/cmos_not/), also used by
    // qa/tests/spice/test_netlist_exporter_spice.cpp's CmosNot case and manually verified live
    // for WI-5 hard tier: a real .tran run returns 6 vectors x 5008 samples.
    SCHEMATIC* sch = loadSchematic( wxS( "spice_netlists/cmos_not/cmos_not" ) );

    kiapi::schematic::commands::RunSchematicSim command;
    command.mutable_document()->set_type( kiapi::common::types::DocumentType::DOCTYPE_SCHEMATIC );
    command.mutable_document()->mutable_project()->set_name(
            sch->Project().GetProjectName().ToStdString() );
    command.mutable_document()->mutable_project()->set_path(
            sch->Project().GetProjectPath().ToStdString() );
    // Leave sim_command empty: use the schematic's own embedded ".tran 1u 5m" directive.

    API_HANDLER_SCH           handler( m_context );
    kiapi::common::ApiRequest request = wrap( command );
    API_RESULT                result = handler.Handle( request );

    if( !result.has_value() )
    {
        BOOST_FAIL( "RunSchematicSim returned status " << result.error().status() << ": "
                                                        << result.error().error_message() );
    }

    BOOST_CHECK_EQUAL( result->status().status(), kiapi::common::ApiStatusCode::AS_OK );

    kiapi::schematic::commands::RunSchematicSimResponse response;
    BOOST_REQUIRE( result->message().UnpackTo( &response ) );

    if( !response.success() )
        BOOST_FAIL( "ngspice run failed; log:\n" << response.log() );

    BOOST_TEST_MESSAGE( "RunSchematicSim returned " << response.vectors_size() << " vectors" );

    for( const kiapi::schematic::commands::SimVector& vector : response.vectors() )
    {
        BOOST_TEST_MESSAGE( "  vector " << vector.name() << " type=" << vector.type()
                                        << " samples=" << vector.re_size() );
    }

    BOOST_CHECK_EQUAL( response.vectors_size(), 6 );

    bool foundTimeVector = false;

    for( const kiapi::schematic::commands::SimVector& vector : response.vectors() )
    {
        BOOST_CHECK_MESSAGE( vector.re_size() == 5008,
                             "vector " << vector.name() << " has " << vector.re_size()
                                       << " samples, expected 5008" );

        if( vector.name() == "time" )
            foundTimeVector = true;
    }

    BOOST_CHECK_MESSAGE( foundTimeVector, "expected a 'time' vector from a .tran run" );
}


BOOST_AUTO_TEST_CASE( RunSchematicSimWrongProjectRejected )
{
    loadSchematic( wxS( "spice_netlists/cmos_not/cmos_not" ) );

    kiapi::schematic::commands::RunSchematicSim command;
    command.mutable_document()->set_type( kiapi::common::types::DocumentType::DOCTYPE_SCHEMATIC );
    // Deliberately omit the project name -- it must match the loaded project's name
    // ("cmos_not") for validateDocument() to accept the request.

    API_HANDLER_SCH           handler( m_context );
    kiapi::common::ApiRequest request = wrap( command );
    API_RESULT                result = handler.Handle( request );

    BOOST_REQUIRE( !result.has_value() );
    BOOST_CHECK_EQUAL( result.error().status(), kiapi::common::ApiStatusCode::AS_BAD_REQUEST );
}


BOOST_AUTO_TEST_SUITE_END()
