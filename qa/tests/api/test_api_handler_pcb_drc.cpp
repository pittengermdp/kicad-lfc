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

// Handler-level proof that WI-2 hard tier (RunPcbDrc, structured DRC violations inline over
// IPC) works headlessly. Mirrors test_api_handler_pcb.cpp's RefillZones pattern: a
// HEADLESS_PCB_CONTEXT wrapping a real BOARD, wrapped in an API_HANDLER_PCB, sent a RunPcbDrc
// request built directly (no NNG socket involved).
//
// The known-violation fixture is qa/data/pcbnew/issue24340 (regression test for issue #24340,
// also exercised directly by qa/tests/pcbnew/drc/test_drc_annular_overlap_issue24340.cpp): two
// modified R_0805 footprints, each with a same-number THT+SMD pad overlap. Only the "control"
// footprint (176, 95.5) has a genuine annular-width violation (0.1 mm annular vs a 0.1524 mm
// constraint); the "bug-case" footprint (130, 95.5) sits exactly on the constraint and must not
// be flagged. RunPcbDrc's test_filter lets us isolate that one error type deterministically
// without having to predict every other DRC check's result on this board.

#include <memory>

#include <boost/test/unit_test.hpp>

#include <wx/filename.h>

#include <qa_utils/wx_utils/unit_test_utils.h>
#include <pcbnew_utils/board_test_utils.h>

#include <api/api_handler_pcb.h>
#include <api/headless_pcb_context.h>
#include <api/board/board_commands.pb.h>
#include <api/common/envelope.pb.h>
#include <api/common/types/base_types.pb.h>

#include <base_units.h>
#include <board.h>
#include <settings/settings_manager.h>


namespace
{

struct API_HANDLER_PCB_DRC_FIXTURE
{
    SETTINGS_MANAGER                      m_settingsManager;
    std::unique_ptr<BOARD>                m_board;
    std::shared_ptr<HEADLESS_PCB_CONTEXT> m_context;

    BOARD* loadBoard( const wxString& aRelPath )
    {
        KI_TEST::LoadBoard( m_settingsManager, aRelPath, m_board );

        BOARD* board = m_board.get();
        m_context = std::make_shared<HEADLESS_PCB_CONTEXT>( std::move( m_board ),
                                                            &m_settingsManager.Prj(), nullptr );
        return board;
    }

    kiapi::common::ApiRequest makeRunDrcRequest( BOARD* aBoard,
            const std::vector<wxString>& aTestFilter,
            kiapi::common::types::DocumentType aDocType =
                    kiapi::common::types::DocumentType::DOCTYPE_PCB ) const
    {
        kiapi::board::commands::RunPcbDrc command;
        command.mutable_document()->set_type( aDocType );
        command.mutable_document()->set_board_filename(
                wxFileName( aBoard->GetFileName() ).GetFullName().ToStdString() );

        for( const wxString& filter : aTestFilter )
            command.add_test_filter( filter.ToStdString() );

        kiapi::common::ApiRequest request;
        request.mutable_header()->set_client_name( "kicad.qa" );
        BOOST_REQUIRE( request.mutable_message()->PackFrom( command ) );

        return request;
    }
};

} // namespace


BOOST_FIXTURE_TEST_SUITE( ApiHandlerPcbDrc, API_HANDLER_PCB_DRC_FIXTURE )


BOOST_AUTO_TEST_CASE( RunPcbDrcAnnularWidthKnownViolation )
{
    BOARD* board = loadBoard( wxS( "issue24340/issue24340" ) );

    API_HANDLER_PCB           handler( m_context );
    kiapi::common::ApiRequest request = makeRunDrcRequest( board, { wxS( "annular_width" ) } );
    API_RESULT                result = handler.Handle( request );

    if( !result.has_value() )
    {
        BOOST_FAIL( "RunPcbDrc returned status " << result.error().status() << ": "
                                                  << result.error().error_message() );
    }

    BOOST_CHECK_EQUAL( result->status().status(), kiapi::common::ApiStatusCode::AS_OK );

    kiapi::board::commands::RunPcbDrcResponse response;
    BOOST_REQUIRE( result->message().UnpackTo( &response ) );

    // Only the control footprint's annular-width violation should survive the test_filter --
    // the bug-case footprint sits exactly on the constraint and is not a violation post-fix.
    BOOST_REQUIRE_EQUAL( response.total_violations(), 1 );
    BOOST_REQUIRE_EQUAL( response.violations_size(), 1 );

    const kiapi::board::commands::DrcViolation& violation = response.violations( 0 );
    BOOST_CHECK_EQUAL( violation.type(), "annular_width" );
    BOOST_CHECK( !violation.excluded() );
    BOOST_REQUIRE_GE( violation.items_size(), 1 );

    // Control THT board position: footprint (176, 95.5) + pad (-1.4, 0) = (174.6, 95.5) mm.
    const double controlXmm = 174.6;
    const double controlYmm = 95.5;
    const double bugXmm     = 128.6;
    const double bugYmm     = 95.5;
    const double tolMm      = 0.5;

    const kiapi::common::types::Vector2& pos = violation.items( 0 ).position();
    const double posXmm = static_cast<double>( pos.x_nm() ) / 1e6;
    const double posYmm = static_cast<double>( pos.y_nm() ) / 1e6;

    BOOST_CHECK_MESSAGE( std::abs( posXmm - controlXmm ) < tolMm
                                 && std::abs( posYmm - controlYmm ) < tolMm,
                         "expected violation at control footprint ("
                                 << controlXmm << ", " << controlYmm << ") mm, got (" << posXmm
                                 << ", " << posYmm << ") mm" );

    BOOST_CHECK_MESSAGE( !( std::abs( posXmm - bugXmm ) < tolMm
                            && std::abs( posYmm - bugYmm ) < tolMm ),
                         "the bug-case footprint at (" << bugXmm << ", " << bugYmm
                                 << ") mm must not be flagged (it sits exactly on the constraint)" );
}


BOOST_AUTO_TEST_CASE( RunPcbDrcWrongDocumentTypeRejected )
{
    BOARD* board = loadBoard( wxS( "issue24340/issue24340" ) );

    API_HANDLER_PCB           handler( m_context );
    kiapi::common::ApiRequest request = makeRunDrcRequest( board, {},
            kiapi::common::types::DocumentType::DOCTYPE_SCHEMATIC );
    API_RESULT                result = handler.Handle( request );

    BOOST_REQUIRE( !result.has_value() );
    BOOST_CHECK_EQUAL( result.error().status(), kiapi::common::ApiStatusCode::AS_BAD_REQUEST );
}


BOOST_AUTO_TEST_SUITE_END()
