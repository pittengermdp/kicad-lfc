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

#ifndef KICAD_SYMBOL_CONTEXT_H
#define KICAD_SYMBOL_CONTEXT_H

#include <memory>
#include <wx/string.h>

class KIWAY;
class LIB_ID;
class LIB_SYMBOL;
class PROJECT;
class SYMBOL_EDIT_FRAME;
class TOOL_MANAGER;


/// Interface for the frame surface that the symbol-editor API handlers need; mirrors
/// FOOTPRINT_CONTEXT (pcbnew/api/footprint_context.h) so that a single LIB_SYMBOL can be
/// opened, edited and saved headlessly, the same way a single FOOTPRINT can be.
///
/// Unlike FOOTPRINT_CONTEXT (which derives from BOARD_CONTEXT, a base shared with the PCB
/// editor), SYMBOL_CONTEXT stands alone: SCH_CONTEXT (api/sch_context.h) is shaped around a
/// whole SCHEMATIC (GetCurrentSheet(), SaveSchematic(), ...) and doesn't fit a single,
/// sheet-less LIB_SYMBOL, so there is no equivalent shared base to derive from here.
class SYMBOL_CONTEXT
{
public:
    virtual ~SYMBOL_CONTEXT() = default;

    /// The LIB_SYMBOL currently loaded for editing.  Cf. FOOTPRINT_CONTEXT::GetBoard().
    virtual LIB_SYMBOL* GetSymbol() const = 0;

    virtual PROJECT& Prj() const = 0;

    virtual TOOL_MANAGER* GetToolManager() const = 0;

    virtual KIWAY* GetKiway() const = 0;

    virtual bool CanAcceptApiCommands() const = 0;

    /// Cf. FOOTPRINT_CONTEXT::GetLoadedFPID()
    virtual LIB_ID GetLoadedSymbolId() const = 0;

    /// Save aSymbol back to the library it was loaded from.
    /// Cf. FOOTPRINT_CONTEXT::SaveFootprint()
    virtual bool SaveSymbol( LIB_SYMBOL* aSymbol ) = 0;

    /// Save aSymbol into the named library (may differ from the library it was loaded from,
    /// e.g. for SaveCopyOfDocument / "Save As").
    /// Cf. FOOTPRINT_CONTEXT::SaveFootprintInLibrary()
    virtual bool SaveSymbolInLibrary( LIB_SYMBOL* aSymbol, const wxString& aLibraryName ) = 0;
};


/// Backs the SYMBOL_EDIT_FRAME (interactive, GUI) constructor of API_HANDLER_SYMBOL.  Cf.
/// CreateFootprintFrameContext() (footprint_context.h / footprint_context.cpp).
std::shared_ptr<SYMBOL_CONTEXT> CreateSymbolFrameContext( SYMBOL_EDIT_FRAME* aFrame );

#endif // KICAD_SYMBOL_CONTEXT_H
