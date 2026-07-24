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

// Mirrors pcbnew/api/headless_footprint_context.cpp, with
// FOOTPRINT/FOOTPRINT_LIBRARY_ADAPTER/PROJECT_PCB swapped for
// LIB_SYMBOL/SYMBOL_LIBRARY_ADAPTER/PROJECT_SCH.

#include <api/headless_symbol_context.h>
#include <lib_symbol.h>
#include <libraries/symbol_library_adapter.h>
#include <project.h>
#include <project_sch.h>
#include <tool/tool_manager.h>
#include <wx/debug.h>


HEADLESS_SYMBOL_CONTEXT::HEADLESS_SYMBOL_CONTEXT( std::unique_ptr<LIB_SYMBOL> aSymbol,
                                                   const LIB_ID& aSymbolId,
                                                   PROJECT* aProject,
                                                   APP_SETTINGS_BASE* aSettings,
                                                   KIWAY* aKiway ) :
        m_symbol( std::move( aSymbol ) ),
        m_symbolId( aSymbolId ),
        m_project( aProject ),
        m_kiway( aKiway ),
        m_toolManager( std::make_unique<TOOL_MANAGER>() )
{
    wxCHECK( m_symbol, /* void */ );
    wxCHECK( m_project, /* void */ );

    // Passing a nullptr TOOLS_HOLDER here (mirroring HEADLESS_FOOTPRINT_CONTEXT and
    // HEADLESS_SCH_CONTEXT exactly) means m_toolManager->GetToolHolder() will be nullptr.
    // API_HANDLER_SYMBOL::createCommit() is responsible for calling
    // SCH_COMMIT::SetHeadlessLibSymbol() with m_symbol.get() so that SCH_COMMIT knows which
    // LIB_SYMBOL is being edited even without a SYMBOL_EDIT_FRAME as the tool holder.
    m_toolManager->SetEnvironment( m_symbol.get(), nullptr, nullptr, aSettings, nullptr );
}


HEADLESS_SYMBOL_CONTEXT::~HEADLESS_SYMBOL_CONTEXT() = default;


LIB_SYMBOL* HEADLESS_SYMBOL_CONTEXT::GetSymbol() const
{
    return m_symbol.get();
}


PROJECT& HEADLESS_SYMBOL_CONTEXT::Prj() const
{
    wxASSERT( m_project );
    return *m_project;
}


TOOL_MANAGER* HEADLESS_SYMBOL_CONTEXT::GetToolManager() const
{
    return m_toolManager.get();
}


LIB_ID HEADLESS_SYMBOL_CONTEXT::GetLoadedSymbolId() const
{
    return m_symbolId;
}


bool HEADLESS_SYMBOL_CONTEXT::SaveSymbol( LIB_SYMBOL* aSymbol )
{
    if( !aSymbol )
        return false;

    wxString libraryName = m_symbolId.GetLibNickname();

    if( libraryName.IsEmpty() )
        return false;

    return SaveSymbolInLibrary( aSymbol, libraryName );
}


bool HEADLESS_SYMBOL_CONTEXT::SaveSymbolInLibrary( LIB_SYMBOL* aSymbol, const wxString& aLibraryName )
{
    if( !aSymbol )
        return false;

    try
    {
        aSymbol->SetLibId( LIB_ID( wxEmptyString, aSymbol->GetLibId().GetLibItemName() ) );

        SYMBOL_LIBRARY_ADAPTER* adapter = PROJECT_SCH::SymbolLibAdapter( m_project );
        adapter->SaveSymbol( aLibraryName, aSymbol );

        aSymbol->SetLibId( LIB_ID( aLibraryName, aSymbol->GetLibId().GetLibItemName() ) );
        m_symbolId = aSymbol->GetLibId();

        return true;
    }
    catch( const IO_ERROR& )
    {
        aSymbol->SetLibId( LIB_ID( aLibraryName, aSymbol->GetLibId().GetLibItemName() ) );
        return false;
    }
}
