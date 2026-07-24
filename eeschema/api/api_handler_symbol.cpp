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

// Behaviourally mirrors pcbnew/api/api_handler_footprint.cpp, adapted to
// LIB_SYMBOL/SYMBOL_CONTEXT/SYMBOL_EDIT_FRAME/SYMBOL_LIBRARY_ADAPTER, with the item-CRUD
// bodies (handleCreateUpdateItemsInternal/deleteItemsInternal/handleGetItems) reworked to fit
// how SCH_COMMIT's "lib editor" mode actually operates: it stages the *whole* LIB_SYMBOL once
// (sch_commit.cpp, pushLibEdit(): "Symbol editor just saves copies of the whole symbol") rather
// than staging individual pins/fields/shapes the way BOARD_COMMIT stages BOARD_ITEMs. So, unlike
// API_HANDLER_BOARD::handleCreateUpdateItemsInternal(), which stages each BOARD_ITEM
// individually via commit->Add()/commit->Modify(), this handler stages the symbol once up front
// (commit->Modify(symbol)) and then mutates symbol->AddDrawItem()/RemoveDrawItem() directly for
// each requested item.

#include <api/api_handler_symbol.h>
#include <api/api_enums.h>
#include <api/api_sch_utils.h>
#include <api/api_utils.h>
#include <lib_symbol.h>
#include <libraries/symbol_library_adapter.h>
#include <magic_enum.hpp>
#include <project.h>
#include <project_sch.h>
#include <sch_commit.h>
#include <sch_field.h>
#include <sch_item.h>
#include <sch_pin.h>
#include <symbol_editor/symbol_edit_frame.h>

#include <api/common/types/base_types.pb.h>

using namespace kiapi::common::commands;
using types::CommandStatus;
using types::DocumentType;
using types::ItemRequestStatus;


// Matches LIB_ITEMS_CONTAINER's own type range exactly (lib_symbol.h:
// "typedef MULTIVECTOR<SCH_ITEM, SCH_SHAPE_T, SCH_PIN_T> LIB_ITEMS_CONTAINER;"), which in
// core/typeinfo.h's KICAD_T enum is the contiguous run
// { SCH_SHAPE_T, SCH_FIELD_T, SCH_TEXT_T, SCH_TEXTBOX_T, SCH_PIN_T } -- i.e. this is not a
// best guess, it is the full set of types a LIB_SYMBOL's draw-item container can hold.
std::set<KICAD_T> API_HANDLER_SYMBOL::s_allowedTypes = {
    SCH_PIN_T,
    SCH_FIELD_T,
    SCH_SHAPE_T,
    SCH_TEXT_T,
    SCH_TEXTBOX_T,
};


API_HANDLER_SYMBOL::API_HANDLER_SYMBOL( SYMBOL_EDIT_FRAME* aFrame ) :
        API_HANDLER_SYMBOL( CreateSymbolFrameContext( aFrame ), aFrame )
{
}


API_HANDLER_SYMBOL::API_HANDLER_SYMBOL( std::shared_ptr<SYMBOL_CONTEXT> aContext,
                                        SYMBOL_EDIT_FRAME* aFrame ) :
        API_HANDLER_EDITOR( aFrame ),
        m_frame( aFrame ),
        m_context( std::move( aContext ) )
{
    registerHandler<OpenLibraryItem, google::protobuf::Empty>(
            &API_HANDLER_SYMBOL::handleOpenLibraryItem );
    registerHandler<GetOpenDocuments, GetOpenDocumentsResponse>(
            &API_HANDLER_SYMBOL::handleGetOpenDocuments );
    registerHandler<SaveDocument, google::protobuf::Empty>(
            &API_HANDLER_SYMBOL::handleSaveDocument );
    registerHandler<SaveCopyOfDocument, google::protobuf::Empty>(
            &API_HANDLER_SYMBOL::handleSaveCopyOfDocument );
    registerHandler<RevertDocument, google::protobuf::Empty>(
            &API_HANDLER_SYMBOL::handleRevertDocument );

    registerHandler<GetItems, GetItemsResponse>( &API_HANDLER_SYMBOL::handleGetItems );
}


SYMBOL_EDIT_FRAME* API_HANDLER_SYMBOL::frame() const
{
    return m_frame;
}


std::unique_ptr<COMMIT> API_HANDLER_SYMBOL::createCommit()
{
    if( m_frame )
        return std::make_unique<SCH_COMMIT>( m_frame );

    // No frame: SCH_COMMIT( TOOL_MANAGER* ) would otherwise derive m_isLibEditor from
    // GetToolHolder(), which is null headless. SetHeadlessLibSymbol() tells the commit which
    // LIB_SYMBOL is being edited and switches it into lib-editor mode so Push()/Revert() use
    // pushLibEdit()/revertLibEdit() instead of the schematic-editing path.
    auto commit = std::make_unique<SCH_COMMIT>( toolManager() );
    commit->SetHeadlessLibSymbol( context()->GetSymbol() );
    return commit;
}


tl::expected<bool, ApiResponseStatus> API_HANDLER_SYMBOL::validateDocumentInternal(
        const DocumentSpecifier& aDocument ) const
{
    if( aDocument.type() != DocumentType::DOCTYPE_SYMBOL )
    {
        ApiResponseStatus e;
        e.set_status( ApiStatusCode::AS_BAD_REQUEST );
        e.set_error_message( "the requested document is not a symbol" );
        return tl::unexpected( e );
    }

    LIB_ID      target     = m_context->GetLoadedSymbolId();
    std::string actualLib  = target.GetUniStringLibNickname().ToStdString();
    std::string actualName = target.GetUniStringLibItemName().ToStdString();

    if( 0 != aDocument.lib_id().library_nickname().compare( actualLib ) )
    {
        ApiResponseStatus e;
        e.set_status( ApiStatusCode::AS_BAD_REQUEST );
        e.set_error_message( fmt::format( "the requested library is {} but the actual library is {}",
            aDocument.lib_id().library_nickname(), actualLib ) );
        return tl::unexpected( e );
    }

    if( 0 != aDocument.lib_id().entry_name().compare( actualName ) )
    {
        ApiResponseStatus e;
        e.set_status( ApiStatusCode::AS_BAD_REQUEST );
        e.set_error_message( fmt::format( "the requested symbol name is {} but the actual name is {}",
            aDocument.lib_id().entry_name(), actualName ) );
        return tl::unexpected( e );
    }

    return true;
}


LIB_SYMBOL* API_HANDLER_SYMBOL::getDefaultContainer()
{
    return context()->GetSymbol();
}


std::optional<SCH_ITEM*> API_HANDLER_SYMBOL::getItemById( const KIID& aId ) const
{
    LIB_SYMBOL* symbol = m_context->GetSymbol();

    if( !symbol )
        return std::nullopt;

    // LIB_SYMBOL has no ResolveItem()-style helper analogous to BOARD::ResolveItem() /
    // SCHEMATIC::ResolveItem() (used by the sibling handlers), so this is a linear scan over
    // GetDrawItems(), which is the single authoritative container backing GetPins()/GetFields()
    // too (see the LIB_ITEMS_CONTAINER note on s_allowedTypes above).
    //
    // MULTIVECTOR's iterator dereferences to a reference (SCH_ITEM&), not a pointer -- unlike
    // e.g. std::vector<SCH_PIN*>::iterator -- so this must iterate by reference.
    for( SCH_ITEM& item : symbol->GetDrawItems() )
    {
        if( item.m_Uuid == aId )
            return &item;
    }

    return std::nullopt;
}


HANDLER_RESULT<LIB_SYMBOL*> API_HANDLER_SYMBOL::validateAndGetSymbol( const DocumentSpecifier& aDocument )
{
    if( std::optional<ApiResponseStatus> busy = checkForBusy() )
        return tl::unexpected( *busy );

    HANDLER_RESULT<bool> documentValidation = validateDocument( aDocument );

    if( !documentValidation )
        return tl::unexpected( documentValidation.error() );

    LIB_SYMBOL* symbol = getDefaultContainer();

    if( !symbol )
    {
        ApiResponseStatus e;
        e.set_status( ApiStatusCode::AS_BAD_REQUEST );
        e.set_error_message( "no symbol is currently loaded" );
        return tl::unexpected( e );
    }

    return symbol;
}


void API_HANDLER_SYMBOL::filterValidSymbolTypes( std::set<KICAD_T>& aTypeList )
{
    std::erase_if( aTypeList,
                   []( KICAD_T aType )
                   {
                       return !s_allowedTypes.contains( aType );
                   } );
}


HANDLER_RESULT<google::protobuf::Empty> API_HANDLER_SYMBOL::handleOpenLibraryItem(
        const HANDLER_CONTEXT<OpenLibraryItem>& aCtx )
{
    if( aCtx.Request.type() != DocumentType::DOCTYPE_SYMBOL )
    {
        ApiResponseStatus e;
        e.set_status( ApiStatusCode::AS_UNHANDLED );
        return tl::unexpected( e );
    }

    // Like API_HANDLER_FOOTPRINT::handleOpenLibraryItem(), this is the GUI-side "switch which
    // item I'm editing" path, requiring a live frame. It is *not* the headless bootstrap path --
    // that's IFACE::handleOpenSymbol() in eeschema.cpp, which builds a HEADLESS_SYMBOL_CONTEXT
    // directly and never goes through a registered handler at all.
    if( !frame() )
    {
        ApiResponseStatus e;
        e.set_status( ApiStatusCode::AS_UNIMPLEMENTED );
        e.set_error_message( "OpenLibraryItem is not available in headless mode; the symbol "
                             "must be opened via the initial IPC OpenDocument request" );
        return tl::unexpected( e );
    }

    SYMBOL_LIBRARY_ADAPTER* adapter = PROJECT_SCH::SymbolLibAdapter( &frame()->Prj() );

    wxString libraryName = aCtx.Request.identifier().library_nickname();
    wxString symbolName = aCtx.Request.identifier().entry_name();

    LIB_ID symbolId( libraryName, symbolName );

    // preload the symbol to make sure it exists and so that we can make a nice error
    try
    {
        // SYMBOL_LIBRARY_ADAPTER::LoadSymbol() returns a non-owning pointer into the adapter's
        // own cache (unlike FOOTPRINT_LIBRARY_ADAPTER::LoadFootprintWithOptionalNickname(),
        // whose doc comment explicitly says the caller owns the result). Do not wrap this in a
        // unique_ptr; it is only used here to check existence.
        LIB_SYMBOL* cached = adapter->LoadSymbol( symbolId );

        if( !cached )
        {
            ApiResponseStatus e;
            e.set_status( ApiStatusCode::AS_BAD_REQUEST );
            e.set_error_message( "could not open symbol" );
            return tl::unexpected( e );
        }
    }
    catch( const IO_ERROR& err )
    {
        ApiResponseStatus e;
        e.set_status( ApiStatusCode::AS_BAD_REQUEST );
        e.set_error_message( fmt::format( "could not open symbol due to IO error {}",
                                          err.Problem().ToStdString() ) );
        return tl::unexpected( e );
    }

    frame()->LoadSymbol( symbolId, /* aUnit */ 0, /* aBodyStyle */ 0 );
    return google::protobuf::Empty();
}


HANDLER_RESULT<GetOpenDocumentsResponse> API_HANDLER_SYMBOL::handleGetOpenDocuments(
        const HANDLER_CONTEXT<GetOpenDocuments>& aCtx )
{
    if( aCtx.Request.type() != DocumentType::DOCTYPE_SYMBOL )
    {
        ApiResponseStatus e;
        e.set_status( ApiStatusCode::AS_UNHANDLED );
        return tl::unexpected( e );
    }

    GetOpenDocumentsResponse response;
    common::types::DocumentSpecifier doc;

    LIB_ID symbolId = m_context->GetLoadedSymbolId();

    doc.set_type( DocumentType::DOCTYPE_SYMBOL );
    doc.mutable_lib_id()->set_library_nickname( symbolId.GetUniStringLibNickname() );
    doc.mutable_lib_id()->set_entry_name( symbolId.GetUniStringLibItemName() );

    if( !project().IsNullProject() )
    {
        doc.mutable_project()->set_name( project().GetProjectName().ToStdString() );
        doc.mutable_project()->set_path( project().GetProjectDirectory().ToStdString() );
    }

    response.mutable_documents()->Add( std::move( doc ) );
    return response;
}


HANDLER_RESULT<google::protobuf::Empty> API_HANDLER_SYMBOL::handleSaveDocument(
        const HANDLER_CONTEXT<SaveDocument>& aCtx )
{
    HANDLER_RESULT<LIB_SYMBOL*> symbol = validateAndGetSymbol( aCtx.Request.document() );

    if( !symbol )
        return tl::unexpected( symbol.error() );

    if( !m_context->SaveSymbol( *symbol ) )
    {
        ApiResponseStatus e;
        e.set_status( ApiStatusCode::AS_BAD_REQUEST );
        e.set_error_message( "failed to save symbol" );
        return tl::unexpected( e );
    }

    return google::protobuf::Empty();
}


HANDLER_RESULT<google::protobuf::Empty> API_HANDLER_SYMBOL::handleSaveCopyOfDocument(
        const HANDLER_CONTEXT<SaveCopyOfDocument>& aCtx )
{
    HANDLER_RESULT<LIB_SYMBOL*> symbol = validateAndGetSymbol( aCtx.Request.document() );

    if( !symbol )
        return tl::unexpected( symbol.error() );

    wxString pathStr = wxString::FromUTF8( aCtx.Request.path() );

    if( pathStr.IsEmpty() )
    {
        ApiResponseStatus e;
        e.set_status( ApiStatusCode::AS_BAD_REQUEST );
        e.set_error_message( "path must contain the new symbol name, "
                             "optionally prefixed with a library nickname (e.g. \"lib:name\")" );
        return tl::unexpected( e );
    }

    // path can be "NewName" (same library) or "LibNick:NewName" (different library)
    LIB_ID targetId;
    targetId.Parse( pathStr );

    wxString libraryName = targetId.GetLibNickname();

    if( libraryName.IsEmpty() )
        libraryName = m_context->GetLoadedSymbolId().GetUniStringLibNickname();

    wxString newName = targetId.GetLibItemName();

    // Clone the symbol so we don't modify the one being edited.
    //
    // FOOTPRINT_CONTEXT's equivalent uses FOOTPRINT::Clone() (the generic EDA_ITEM::Clone()
    // virtual). Neither LIB_SYMBOL nor its SYMBOL base overrides Clone(), so calling it here
    // would fall through to EDA_ITEM's un-overridden base implementation. LIB_SYMBOL has an
    // explicit copy constructor instead (lib_symbol.h), which is used here.
    std::unique_ptr<LIB_SYMBOL> copy( new LIB_SYMBOL( **symbol ) );
    copy->SetLibId( LIB_ID( libraryName, newName ) );

    if( !m_context->SaveSymbolInLibrary( copy.get(), libraryName ) )
    {
        ApiResponseStatus e;
        e.set_status( ApiStatusCode::AS_BAD_REQUEST );
        e.set_error_message( fmt::format( "failed to save symbol copy '{}' to library '{}'",
                                          newName.ToStdString(),
                                          libraryName.ToStdString() ) );
        return tl::unexpected( e );
    }

    return google::protobuf::Empty();
}


HANDLER_RESULT<google::protobuf::Empty> API_HANDLER_SYMBOL::handleRevertDocument(
        const HANDLER_CONTEXT<RevertDocument>& aCtx )
{
    if( std::optional<ApiResponseStatus> busy = checkForBusy() )
        return tl::unexpected( *busy );

    HANDLER_RESULT<bool> documentValidation = validateDocument( aCtx.Request.document() );

    if( !documentValidation )
        return tl::unexpected( documentValidation.error() );

    // Unlike API_HANDLER_FOOTPRINT::handleRevertDocument(), which dereferences frame()
    // unconditionally and would crash headless, this adds an explicit headless guard. There is
    // no headless "revert to last saved" operation defined yet -- reloading from
    // SYMBOL_LIBRARY_ADAPTER and swapping it into a new HEADLESS_SYMBOL_CONTEXT would be the
    // natural equivalent, but that requires cooperation from the IFACE that owns the context
    // (eeschema.cpp), which this handler has no access to.
    if( !frame() )
    {
        ApiResponseStatus e;
        e.set_status( ApiStatusCode::AS_UNIMPLEMENTED );
        e.set_error_message( "RevertDocument is not available in headless mode" );
        return tl::unexpected( e );
    }

    frame()->GetScreen()->SetContentModified( false );
    frame()->Revert( false ); // aConfirm = false: dialog is suppressed by ^

    return google::protobuf::Empty();
}


HANDLER_RESULT<GetItemsResponse> API_HANDLER_SYMBOL::handleGetItems( const HANDLER_CONTEXT<GetItems>& aCtx )
{
    if( std::optional<ApiResponseStatus> busy = checkForBusy() )
        return tl::unexpected( *busy );

    if( !validateItemHeaderDocument( aCtx.Request.header() ) )
    {
        ApiResponseStatus e;
        // No message needed for AS_UNHANDLED; this is an internal flag for the API server
        e.set_status( ApiStatusCode::AS_UNHANDLED );
        return tl::unexpected( e );
    }

    LIB_SYMBOL* symbol = getDefaultContainer();

    if( !symbol )
    {
        ApiResponseStatus e;
        e.set_status( ApiStatusCode::AS_BAD_REQUEST );
        e.set_error_message( "no symbol is currently loaded" );
        return tl::unexpected( e );
    }

    std::set<KICAD_T> typesRequested;

    for( KICAD_T type : API_HANDLER_EDITOR::parseRequestedItemTypes( aCtx.Request.types() ) )
        typesRequested.insert( type );

    filterValidSymbolTypes( typesRequested );

    if( typesRequested.empty() )
    {
        ApiResponseStatus e;
        e.set_status( ApiStatusCode::AS_BAD_REQUEST );
        e.set_error_message( "none of the requested types are valid for a Symbol object" );
        return tl::unexpected( e );
    }

    GetItemsResponse response;

    // A single pass over GetDrawItems() is used here rather than the per-type
    // GetPins()/GetFields()/GraphicalItems()-style dispatch that
    // API_HANDLER_FOOTPRINT::handleGetItems() uses, since GetDrawItems() is the one
    // authoritative container backing GetPins()/GetFields() too.
    for( SCH_ITEM& item : symbol->GetDrawItems() )
    {
        if( !typesRequested.count( item.Type() ) )
            continue;

        google::protobuf::Any itemBuf;
        item.Serialize( itemBuf );
        response.mutable_items()->Add( std::move( itemBuf ) );
    }

    response.set_status( ItemRequestStatus::IRS_OK );
    return response;
}


std::optional<EDA_ITEM*> API_HANDLER_SYMBOL::getItemFromDocument( const DocumentSpecifier& aDocument,
                                                                   const KIID& aId )
{
    if( !validateDocument( aDocument ) )
        return std::nullopt;

    std::optional<SCH_ITEM*> item = getItemById( aId );

    if( !item )
        return std::nullopt;

    return static_cast<EDA_ITEM*>( *item );
}


HANDLER_RESULT<ItemRequestStatus> API_HANDLER_SYMBOL::handleCreateUpdateItemsInternal( bool aCreate,
        const std::string& aClientName,
        const types::ItemHeader& aHeader,
        const google::protobuf::RepeatedPtrField<google::protobuf::Any>& aItems,
        std::function<void( ItemStatus, google::protobuf::Any )> aItemHandler )
{
    ApiResponseStatus e;

    auto containerResult = validateItemHeaderDocument( aHeader );

    if( !containerResult && containerResult.error().status() == ApiStatusCode::AS_UNHANDLED )
    {
        // No message needed for AS_UNHANDLED; this is an internal flag for the API server
        e.set_status( ApiStatusCode::AS_UNHANDLED );
        return tl::unexpected( e );
    }
    else if( !containerResult )
    {
        e.CopyFrom( containerResult.error() );
        return tl::unexpected( e );
    }

    // A LIB_SYMBOL never has sub-containers (a symbol is not itself nested inside another
    // symbol), so -- unlike API_HANDLER_BOARD::handleCreateUpdateItemsInternal(), which
    // resolves an explicit container KIID from the header to support footprints-within-a-board
    // -- containerResult's optional KIID is intentionally ignored here; the container is
    // always getDefaultContainer().
    LIB_SYMBOL* symbol = getDefaultContainer();

    if( !symbol )
    {
        e.set_status( ApiStatusCode::AS_BAD_REQUEST );
        e.set_error_message( "no symbol is currently loaded" );
        return tl::unexpected( e );
    }

    // SCH_COMMIT's lib-editor mode stages the *whole* LIB_SYMBOL once (for undo) and expects
    // the caller to have already mutated the live symbol directly -- see the file header
    // comment. So, unlike API_HANDLER_BOARD, this handler stages the symbol once up front and
    // then mutates symbol->AddDrawItem()/RemoveDrawItem() directly for each requested item.
    SCH_COMMIT* commit = static_cast<SCH_COMMIT*>( getCurrentCommit( aClientName ) );
    commit->Modify( symbol );

    for( const google::protobuf::Any& anyItem : aItems )
    {
        ItemStatus status;
        std::optional<KICAD_T> type = TypeNameFromAny( anyItem );

        if( !type || !s_allowedTypes.contains( *type ) )
        {
            status.set_code( ItemStatusCode::ISC_INVALID_TYPE );
            status.set_error_message( fmt::format( "Could not decode a valid symbol item type "
                                                    "from {}", anyItem.type_url() ) );
            aItemHandler( status, anyItem );
            continue;
        }

        // CreateItemForType() (eeschema/api/api_sch_utils.cpp) already special-cases SCH_PIN_T
        // with a LIB_SYMBOL_T container.
        std::unique_ptr<EDA_ITEM> created = CreateItemForType( *type, symbol );

        if( !created )
        {
            status.set_code( ItemStatusCode::ISC_INVALID_TYPE );
            status.set_error_message( fmt::format( "Tried to create an item of type {}, which "
                                                    "is unhandled for a Symbol object",
                                                    magic_enum::enum_name( *type ) ) );
            aItemHandler( status, anyItem );
            continue;
        }

        auto* item = static_cast<SCH_ITEM*>( created.get() );

        if( !item->Deserialize( anyItem ) )
        {
            e.set_status( ApiStatusCode::AS_BAD_REQUEST );
            e.set_error_message( fmt::format( "could not unpack {} from request",
                                              item->GetClass().ToStdString() ) );
            return tl::unexpected( e );
        }

        std::optional<SCH_ITEM*> existingItem = getItemById( item->m_Uuid );

        if( aCreate && existingItem )
        {
            status.set_code( ItemStatusCode::ISC_EXISTING );
            status.set_error_message( fmt::format( "an item with UUID {} already exists",
                                                   item->m_Uuid.AsStdString() ) );
            aItemHandler( status, anyItem );
            continue;
        }
        else if( !aCreate && !existingItem )
        {
            status.set_code( ItemStatusCode::ISC_NONEXISTENT );
            status.set_error_message( fmt::format( "an item with UUID {} does not exist",
                                                   item->m_Uuid.AsStdString() ) );
            aItemHandler( status, anyItem );
            continue;
        }

        status.set_code( ItemStatusCode::ISC_OK );
        google::protobuf::Any newItem;

        if( aCreate )
        {
            SCH_ITEM* releasedItem = static_cast<SCH_ITEM*>( created.release() );
            symbol->AddDrawItem( releasedItem );
            releasedItem->Serialize( newItem );
        }
        else
        {
            // Mirrors the non-FOOTPRINT/non-GROUP branch of
            // API_HANDLER_BOARD::handleCreateUpdateItemsInternal(), which modifies the existing
            // item in place rather than remove-and-replace. SCH_ITEM doesn't expose CopyFrom()
            // the way BOARD_ITEM does; SwapItemData() (used the same way by
            // API_HANDLER_SCH::handleCreateUpdateItemsInternal()) is used instead.
            SCH_ITEM* target = *existingItem;
            target->SwapItemData( item );
            target->Serialize( newItem );
        }

        aItemHandler( status, newItem );
    }

    if( !m_activeClients.contains( aClientName ) )
    {
        pushCurrentCommit( aClientName, aCreate ? _( "Created symbol items via API" )
                                                : _( "Modified symbol items via API" ) );
    }

    return ItemRequestStatus::IRS_OK;
}


void API_HANDLER_SYMBOL::deleteItemsInternal( std::map<KIID, ItemDeletionStatus>& aItemsToDelete,
                                              const std::string& aClientName )
{
    LIB_SYMBOL* symbol = getDefaultContainer();

    if( !symbol )
        return;

    // See the commit-staging note in handleCreateUpdateItemsInternal() above.
    SCH_COMMIT* commit = static_cast<SCH_COMMIT*>( getCurrentCommit( aClientName ) );
    commit->Modify( symbol );

    for( auto& [id, status] : aItemsToDelete )
    {
        std::optional<SCH_ITEM*> item = getItemById( id );

        if( !item )
            continue;

        if( !s_allowedTypes.contains( ( *item )->Type() ) )
        {
            status = ItemDeletionStatus::IDS_IMMUTABLE;
            continue;
        }

        symbol->RemoveDrawItem( *item );
        status = ItemDeletionStatus::IDS_OK;
    }

    if( !m_activeClients.contains( aClientName ) )
        pushCurrentCommit( aClientName, _( "Deleted symbol items via API" ) );
}
