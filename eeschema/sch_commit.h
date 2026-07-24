/*
 * This program source code file is part of KiCad, a free EDA CAD application.
 *
 * Copyright (C) 2016 CERN
 * Copyright The KiCad Developers, see AUTHORS.txt for contributors.
 * @author Tomasz Wlostowski <tomasz.wlostowski@cern.ch>
 *
 * This program is free software; you can redistribute it and/or
 * modify it under the terms of the GNU General Public License
 * as published by the Free Software Foundation; either version 2
 * of the License, or (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program.  If not, see <https://www.gnu.org/licenses/>.
 */

#pragma once

#include <commit.h>

class PICKED_ITEMS_LIST;
class TOOL_MANAGER;
class SCH_EDIT_FRAME;
class SCH_BASE_FRAME;
class EDA_DRAW_FRAME;
class TOOL_BASE;
class LIB_SYMBOL;

template<class T>
class SCH_TOOL_BASE;

#define SKIP_UNDO          0x0001
#define APPEND_UNDO        0x0002
#define SKIP_SET_DIRTY     0x0004

class SCH_COMMIT : public COMMIT
{
public:
    SCH_COMMIT( TOOL_MANAGER* aToolMgr );
    SCH_COMMIT( EDA_DRAW_FRAME* aFrame );
    SCH_COMMIT( SCH_TOOL_BASE<SCH_BASE_FRAME>* aFrame );

    virtual ~SCH_COMMIT();

    /**
     * Provide the LIB_SYMBOL being edited when this commit runs without a SYMBOL_EDIT_FRAME
     * (i.e. headless, driven over the IPC API). In the GUI the current symbol comes from the
     * frame; headless there is no frame, so callers set it here. Non-owning.
     *
     * The constructors that take a TOOL_MANAGER* alone (no frame) derive m_isLibEditor from
     * the tool holder, which is null headless, so it defaults to false. Providing a non-null
     * headless symbol here means this commit is editing a LIB_SYMBOL, so it also switches the
     * commit into lib-editor mode (the same mode a SYMBOL_EDIT_FRAME-bound commit gets
     * automatically).
     */
    void SetHeadlessLibSymbol( LIB_SYMBOL* aSymbol )
    {
        m_headlessLibSymbol = aSymbol;

        if( aSymbol )
            m_isLibEditor = true;
    }

    virtual void Push( const wxString& aMessage = wxT( "A commit" ), int aCommitFlags = 0 ) override;

    virtual void Revert() override;
    COMMIT& Stage( EDA_ITEM *aItem, CHANGE_TYPE aChangeType, BASE_SCREEN *aScreen = nullptr,
                   RECURSE_MODE aRecurse = RECURSE_MODE::NO_RECURSE ) override;
    COMMIT& Stage( std::vector<EDA_ITEM*> &container, CHANGE_TYPE aChangeType,
                   BASE_SCREEN *aScreen = nullptr ) override;

private:
    EDA_ITEM* undoLevelItem( EDA_ITEM* aItem ) const override;

    EDA_ITEM* makeImage( EDA_ITEM* aItem ) const override;

    /// Current lib symbol from the SYMBOL_EDIT_FRAME, or the headless symbol when frameless.
    LIB_SYMBOL* getCurrentLibSymbol() const;

    void pushLibEdit(  const wxString& aMessage, int aCommitFlags );
    void pushSchEdit(  const wxString& aMessage, int aCommitFlags );

    void revertLibEdit();

private:
    TOOL_MANAGER*  m_toolMgr;
    bool           m_isLibEditor;
    LIB_SYMBOL*    m_headlessLibSymbol = nullptr;  ///< non-owning; used when there is no frame
};
