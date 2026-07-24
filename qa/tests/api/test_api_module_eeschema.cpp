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

// Boost.Test entry point for qa_api_eeschema. Mirrors test_api_module.cpp (the qa_api entry
// point), but registers EESCHEMA_SETTINGS instead of PCBNEW_SETTINGS since this binary links
// eeschema_kiface_objects rather than pcbnew_kiface_objects -- see the comment in
// qa/tests/api/CMakeLists.txt for why this is a separate executable at all.

#include <boost/test/unit_test.hpp>
#include <wx/app.h>

#include <mock_pgm_base.h>
#include <eeschema_settings.h>
#include <pgm_base.h>
#include <settings/settings_manager.h>
#include <qa_utils/wx_utils/wx_assert.h>
#include <locale_io.h>

bool init_unit_test()
{
    SetPgm( new MOCK_PGM_BASE() );

    boost::unit_test::framework::master_test_suite().p_name.value = "IPC API tests (eeschema)";

    wxApp::SetInstance( new wxAppConsole );

    // Ensure the "C" locale is used
    LOCALE_IO dummy;

    bool ok = wxInitialize( boost::unit_test::framework::master_test_suite().argc,
                            boost::unit_test::framework::master_test_suite().argv );

    if( ok )
    {
        wxSetAssertHandler( &KI_TEST::wxAssertThrower );

        Pgm().InitPgm( true, true );
        Pgm().GetSettingsManager().LoadProject( "" );

        Pgm().GetSettingsManager().RegisterSettings( new EESCHEMA_SETTINGS, false );
    }

    return ok;
}


int main( int argc, char* argv[] )
{
    return boost::unit_test::unit_test_main( &init_unit_test, argc, argv );
}
