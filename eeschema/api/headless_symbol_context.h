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

// Mirrors pcbnew/api/headless_footprint_context.h.

#ifndef KICAD_HEADLESS_SYMBOL_CONTEXT_H
#define KICAD_HEADLESS_SYMBOL_CONTEXT_H

#include <memory>

#include <lib_id.h>

#include <api/symbol_context.h>

class APP_SETTINGS_BASE;
class KIWAY;
class LIB_SYMBOL;
class PROJECT;
class TOOL_MANAGER;


class HEADLESS_SYMBOL_CONTEXT : public SYMBOL_CONTEXT
{
public:
    HEADLESS_SYMBOL_CONTEXT( std::unique_ptr<LIB_SYMBOL> aSymbol, const LIB_ID& aSymbolId,
                             PROJECT* aProject, APP_SETTINGS_BASE* aSettings,
                             KIWAY* aKiway = nullptr );

    ~HEADLESS_SYMBOL_CONTEXT() override;

    LIB_SYMBOL* GetSymbol() const override;

    PROJECT& Prj() const override;

    TOOL_MANAGER* GetToolManager() const override;

    KIWAY* GetKiway() const override { return m_kiway; }

    bool CanAcceptApiCommands() const override { return true; }

    LIB_ID GetLoadedSymbolId() const override;

    bool SaveSymbol( LIB_SYMBOL* aSymbol ) override;

    bool SaveSymbolInLibrary( LIB_SYMBOL* aSymbol, const wxString& aLibraryName ) override;

private:
    // Unlike HEADLESS_FOOTPRINT_CONTEXT, which wraps its FOOTPRINT in a throwaway BOARD
    // (BOARD_USE::FPHOLDER) purely so TOOL_MANAGER::SetEnvironment() and BOARD_COMMIT have a
    // model to point at, LIB_SYMBOL is itself a top-level EDA_ITEM (via SYMBOL) with no
    // required parent document, so no wrapper object is needed here -- m_symbol is handed to
    // TOOL_MANAGER::SetEnvironment() directly.
    std::unique_ptr<LIB_SYMBOL>   m_symbol;
    LIB_ID                        m_symbolId;
    PROJECT*                      m_project;
    KIWAY*                        m_kiway;
    std::unique_ptr<TOOL_MANAGER> m_toolManager;
};

#endif // KICAD_HEADLESS_SYMBOL_CONTEXT_H
