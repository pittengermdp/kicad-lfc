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

// Behaviourally mirrors pcbnew/api/api_handler_footprint.h (registers
// OpenLibraryItem/GetOpenDocuments/SaveDocument/SaveCopyOfDocument/RevertDocument/GetItems,
// overrides createCommit/thisDocumentType/validateDocumentInternal/getDefaultContainer).
//
// It does NOT mirror API_HANDLER_FOOTPRINT's *inheritance*, though. API_HANDLER_FOOTPRINT
// extends API_HANDLER_BOARD, a genuine shared base used by both the PCB editor and the
// footprint editor for BOARD_CONTEXT-flavoured item CRUD. eeschema has no equivalent shared
// base for "schematic-shaped item CRUD" -- API_HANDLER_SCH implements that logic directly
// rather than delegating to an intermediate class, and extending it here would drag in
// sheet-hierarchy, netlist and plot/BOM job machinery that makes no sense for a single,
// sheet-less LIB_SYMBOL. So API_HANDLER_SYMBOL instead extends API_HANDLER_EDITOR directly --
// the same relationship API_HANDLER_SCH itself has -- and its member layout
// (m_frame / m_context / s_allowedTypes) follows API_HANDLER_SCH's convention.

#ifndef KICAD_API_HANDLER_SYMBOL_H
#define KICAD_API_HANDLER_SYMBOL_H

#include <api/api_handler_editor.h>
#include <api/symbol_context.h>
#include <api/common/commands/project_commands.pb.h>
#include <google/protobuf/empty.pb.h>
#include <kiid.h>

using namespace kiapi;
using namespace kiapi::common;

class LIB_SYMBOL;
class SCH_ITEM;
class SYMBOL_EDIT_FRAME;


class API_HANDLER_SYMBOL : public API_HANDLER_EDITOR
{
public:
    API_HANDLER_SYMBOL( SYMBOL_EDIT_FRAME* aFrame );
    API_HANDLER_SYMBOL( std::shared_ptr<SYMBOL_CONTEXT> aContext,
                        SYMBOL_EDIT_FRAME* aFrame = nullptr );

private:
    HANDLER_RESULT<google::protobuf::Empty> handleOpenLibraryItem(
            const HANDLER_CONTEXT<commands::OpenLibraryItem>& aCtx );

    HANDLER_RESULT<commands::GetOpenDocumentsResponse> handleGetOpenDocuments(
            const HANDLER_CONTEXT<commands::GetOpenDocuments>& aCtx );

    HANDLER_RESULT<google::protobuf::Empty> handleSaveDocument(
            const HANDLER_CONTEXT<commands::SaveDocument>& aCtx );

    HANDLER_RESULT<google::protobuf::Empty> handleSaveCopyOfDocument(
            const HANDLER_CONTEXT<commands::SaveCopyOfDocument>& aCtx );

    HANDLER_RESULT<google::protobuf::Empty> handleRevertDocument(
            const HANDLER_CONTEXT<commands::RevertDocument>& aCtx );

    HANDLER_RESULT<commands::GetItemsResponse> handleGetItems(
            const HANDLER_CONTEXT<commands::GetItems>& aCtx );

protected:
    /// Returns a SCH_COMMIT bound either to the live SYMBOL_EDIT_FRAME, or (headless) to the
    /// context's TOOL_MANAGER with SetHeadlessLibSymbol() pointed at the loaded LIB_SYMBOL, so
    /// that SCH_COMMIT operates in its lib-editor mode without needing a frame.
    std::unique_ptr<COMMIT> createCommit() override;

    kiapi::common::types::DocumentType thisDocumentType() const override
    {
        return kiapi::common::types::DOCTYPE_SYMBOL;
    }

    // Symbols use schematic internal units, like the schematic editor itself
    // (API_HANDLER_SCH::getIuScale(), api_handler_sch.h).
    const EDA_IU_SCALE& getIuScale() const override { return schIUScale; }

    tl::expected<bool, ApiResponseStatus> validateDocumentInternal( const DocumentSpecifier& aDocument ) const override;

    HANDLER_RESULT<types::ItemRequestStatus> handleCreateUpdateItemsInternal( bool aCreate,
            const std::string& aClientName,
            const types::ItemHeader& aHeader,
            const google::protobuf::RepeatedPtrField<google::protobuf::Any>& aItems,
            std::function<void( commands::ItemStatus, google::protobuf::Any )> aItemHandler )
            override;

    void deleteItemsInternal( std::map<KIID, commands::ItemDeletionStatus>& aItemsToDelete,
                              const std::string& aClientName ) override;

    std::optional<EDA_ITEM*> getItemFromDocument( const DocumentSpecifier& aDocument,
                                                  const KIID& aId ) override;

    /// Cf. API_HANDLER_BOARD::getDefaultContainer(), which returns board() when no explicit
    /// container KIID is given. A LIB_SYMBOL never has sub-containers the way a BOARD can
    /// contain multiple FOOTPRINTs, so this always resolves to the single loaded symbol.
    virtual LIB_SYMBOL* getDefaultContainer();

    SYMBOL_CONTEXT* context() const { return m_context.get(); }

    TOOL_MANAGER* toolManager() const { return context()->GetToolManager(); }

    PROJECT& project() const { return context()->Prj(); }

private:
    SYMBOL_EDIT_FRAME* frame() const;

    HANDLER_RESULT<LIB_SYMBOL*> validateAndGetSymbol( const DocumentSpecifier& aDocument );

    std::optional<SCH_ITEM*> getItemById( const KIID& aId ) const;

    void filterValidSymbolTypes( std::set<KICAD_T>& aTypeList );

    /// Item types that are valid children of a LIB_SYMBOL. Matches LIB_ITEMS_CONTAINER's own
    /// type range (lib_symbol.h: MULTIVECTOR<SCH_ITEM, SCH_SHAPE_T, SCH_PIN_T>), which is the
    /// authoritative set of item types a LIB_SYMBOL's draw-item container can actually hold.
    static std::set<KICAD_T> s_allowedTypes;

    SYMBOL_EDIT_FRAME*              m_frame;
    std::shared_ptr<SYMBOL_CONTEXT> m_context;
};


#endif //KICAD_API_HANDLER_SYMBOL_H
