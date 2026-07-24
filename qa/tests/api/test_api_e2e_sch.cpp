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

// End-to-end (real NNG socket, real kicad-cli api-server subprocess) coverage for WI-3
// (PlaceSymbol). Mirrors test_api_e2e.cpp's pattern (API_SERVER_E2E_FIXTURE / API_TEST_CLIENT),
// but opens a *schematic* document rather than a board -- test_api_e2e.cpp only exercises
// DOCTYPE_PCB today. This proves PlaceSymbol's wire serialization and process-boundary crossing
// on top of the handler-level coverage in test_api_handler_sch.cpp.

#include <boost/test/unit_test.hpp>

#include "api_e2e_utils.h"

#include <api/api_utils.h>
#include <api/schematic/schematic_types.pb.h>

#include <base_units.h>
#include <qa_utils/wx_utils/unit_test_utils.h>


BOOST_AUTO_TEST_SUITE( ApiE2ESchematic )


BOOST_FIXTURE_TEST_CASE( PlaceSymbolRoundTrip, API_SERVER_E2E_FIXTURE )
{
    BOOST_REQUIRE_MESSAGE( Start(), LastError() );

    wxString schPath = wxString::FromUTF8( KI_TEST::GetEeschemaTestDataDir() )
                        + wxS( "netlists/test_hier_no_connect/test_hier_no_connect.kicad_sch" );

    kiapi::common::types::DocumentSpecifier document;
    BOOST_REQUIRE_MESSAGE( Client().OpenDocument( schPath, kiapi::common::types::DOCTYPE_SCHEMATIC,
                                                  &document ),
                           "OpenDocument failed: " + Client().LastError() );

    const VECTOR2I requestedPos( schIUScale.MilsToIU( 500 ), schIUScale.MilsToIU( 300 ) );

    kiapi::schematic::types::PlaceSymbol command;
    command.mutable_lib_id()->set_library_nickname( "TEST_LIB" );
    command.mutable_lib_id()->set_entry_name( "TEST_SINGLE" );
    command.set_reference( "U100" );
    kiapi::common::PackVector2( *command.mutable_position(), requestedPos, schIUScale );

    kiapi::common::ApiResponse response;
    BOOST_REQUIRE_MESSAGE( Client().SendCommand( command, &response ),
                           "PlaceSymbol failed to send: " + Client().LastError() );

    BOOST_REQUIRE_MESSAGE( response.status().status() == kiapi::common::ApiStatusCode::AS_OK,
                           "PlaceSymbol returned status "
                                   << response.status().status() << ": "
                                   << response.status().error_message() );

    kiapi::schematic::types::PlaceSymbolResponse placeResponse;
    BOOST_REQUIRE( response.message().UnpackTo( &placeResponse ) );
    BOOST_REQUIRE( placeResponse.has_placed_symbol() );

    // Same correctness bar as the Layer-A handler test (test_api_handler_sch.cpp): the right
    // LIB_SYMBOL was resolved, and the position round-trips exactly (nm-for-nm), not scaled by
    // the schematic-vs-pcbnew IU factor of 100 that was a real bug fixed alongside WI-3.
    BOOST_CHECK_EQUAL( placeResponse.placed_symbol().definition().id().library_nickname(),
                       "TEST_LIB" );
    BOOST_CHECK_EQUAL( placeResponse.placed_symbol().definition().id().entry_name(),
                       "TEST_SINGLE" );
    BOOST_CHECK_EQUAL( placeResponse.placed_symbol().position().x_nm(), command.position().x_nm() );
    BOOST_CHECK_EQUAL( placeResponse.placed_symbol().position().y_nm(), command.position().y_nm() );
}


BOOST_AUTO_TEST_SUITE_END()
