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

// Mirrors pcbnew/api/footprint_context.cpp's FOOTPRINT_EDIT_FRAME_CONTEXT.  Backs
// API_HANDLER_SYMBOL's SYMBOL_EDIT_FRAME* constructor for the live (GUI) Symbol Editor; not
// used by the headless open/edit/save path (see HEADLESS_SYMBOL_CONTEXT for that).
//
// Unlike FOOTPRINT_EDIT_FRAME, which already has SaveFootprint()/SaveFootprintInLibrary()
// methods that FOOTPRINT_EDIT_FRAME_CONTEXT just forwards to, SYMBOL_EDIT_FRAME has no
// equivalent plain "save the current symbol to a given library" method (only the more
// specialized SaveSymbolCopyAs()/SaveLibraryAs()), so SaveSymbol()/SaveSymbolInLibrary() here
// go straight to the project's SYMBOL_LIBRARY_ADAPTER, the same way HEADLESS_SYMBOL_CONTEXT
// does.

#include <api/symbol_context.h>

#include <lib_symbol.h>
#include <libraries/symbol_library_adapter.h>
#include <project_sch.h>
#include <symbol_editor/symbol_edit_frame.h>


class SYMBOL_EDIT_FRAME_CONTEXT : public SYMBOL_CONTEXT
{
public:
    explicit SYMBOL_EDIT_FRAME_CONTEXT( SYMBOL_EDIT_FRAME* aFrame ) :
            m_frame( aFrame )
    {
    }

    LIB_SYMBOL* GetSymbol() const override
    {
        return m_frame->GetCurSymbol();
    }

    PROJECT& Prj() const override
    {
        return m_frame->Prj();
    }

    TOOL_MANAGER* GetToolManager() const override
    {
        return m_frame->GetToolManager();
    }

    KIWAY* GetKiway() const override
    {
        return &m_frame->Kiway();
    }

    bool CanAcceptApiCommands() const override
    {
        return m_frame->CanAcceptApiCommands();
    }

    LIB_ID GetLoadedSymbolId() const override
    {
        if( LIB_SYMBOL* symbol = m_frame->GetCurSymbol() )
            return symbol->GetLibId();

        return LIB_ID();
    }

    bool SaveSymbol( LIB_SYMBOL* aSymbol ) override
    {
        if( !aSymbol )
            return false;

        wxString libraryName = aSymbol->GetLibId().GetLibNickname();

        if( libraryName.IsEmpty() )
            return false;

        return SaveSymbolInLibrary( aSymbol, libraryName );
    }

    bool SaveSymbolInLibrary( LIB_SYMBOL* aSymbol, const wxString& aLibraryName ) override
    {
        if( !aSymbol )
            return false;

        try
        {
            SYMBOL_LIBRARY_ADAPTER* adapter = PROJECT_SCH::SymbolLibAdapter( &m_frame->Prj() );
            adapter->SaveSymbol( aLibraryName, aSymbol );
            return true;
        }
        catch( const IO_ERROR& )
        {
            return false;
        }
    }

private:
    SYMBOL_EDIT_FRAME* m_frame;
};


std::shared_ptr<SYMBOL_CONTEXT> CreateSymbolFrameContext( SYMBOL_EDIT_FRAME* aFrame )
{
    return std::make_shared<SYMBOL_EDIT_FRAME_CONTEXT>( aFrame );
}
