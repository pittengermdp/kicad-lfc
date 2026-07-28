/*
 * This program source code file is part of KiCad, a free EDA CAD application.
 *
 * Copyright The KiCad Developers, see AUTHORS.TXT for contributors.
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

#include <qa_utils/wx_utils/unit_test_utils.h>

#include <cmath>

#include <transline_calculations/coupled_stripline.h>
#include <transline_calculations/units.h>
#include <transline_calculations/units_scales.h>


namespace TC = TRANSLINE_CALCULATIONS;
using TCP = TRANSLINE_PARAMETERS;


namespace
{
// Builds a coupled stripline instance with the fixture geometry described in the task spec.
// b = 20 mil substrate, symmetric (strip centred), W = 8 mil, S = 8 mil, T = 0.7 mil,
// εr = 4.3, tan δ = 0.02, σ = 5.8e7 S/m, f = 1 GHz, L = 100 mm.
COUPLED_STRIPLINE MakeFixture()
{
    const double b = 20.0 * TC::UNIT_MIL;
    const double w = 8.0 * TC::UNIT_MIL;
    const double s = 8.0 * TC::UNIT_MIL;
    const double t = 0.7 * TC::UNIT_MIL;

    COUPLED_STRIPLINE calc;
    calc.SetParameter( TCP::EPSILONR, 4.3 );
    calc.SetParameter( TCP::TAND, 0.02 );
    calc.SetParameter( TCP::MUR, 1.0 );
    calc.SetParameter( TCP::MURC, 1.0 );
    calc.SetParameter( TCP::ROUGH, 0.0 );
    calc.SetParameter( TCP::SIGMA, 5.8e7 );
    calc.SetParameter( TCP::H, b );
    calc.SetParameter( TCP::PHYS_WIDTH, w );
    calc.SetParameter( TCP::PHYS_S, s );
    calc.SetParameter( TCP::T, t );
    calc.SetParameter( TCP::PHYS_LEN, 100.0 * TC::UNIT_MM );
    calc.SetParameter( TCP::FREQUENCY, 1.0e9 );
    return calc;
}
} // namespace


BOOST_AUTO_TEST_SUITE( CoupledStriplineLosses )


BOOST_AUTO_TEST_CASE( DielectricLossIsFiniteAndSymmetric )
{
    COUPLED_STRIPLINE calc = MakeFixture();
    calc.Analyse();

    auto& results = calc.GetAnalysisResults();
    const double loss_d_e = results.at(TCP::ATTEN_DILECTRIC_EVEN).first;
    const double loss_d_o = results.at(TCP::ATTEN_DILECTRIC_ODD).first;

    BOOST_TEST( loss_d_e > 0.0 );
    BOOST_TEST( loss_d_o > 0.0 );

    // Homogeneous TEM dielectric means even and odd modes see the same εr_eff
    BOOST_TEST( std::fabs( loss_d_e - loss_d_o ) / loss_d_e < 0.001 );
}


BOOST_AUTO_TEST_CASE( DielectricLossMatchesClosedForm )
{
    COUPLED_STRIPLINE calc = MakeFixture();
    calc.Analyse();

    auto& results = calc.GetAnalysisResults();
    const double loss_d_e = results.at(TCP::ATTEN_DILECTRIC_EVEN).first;

    // α_d = π · f · √εr · tan δ / c  (Np/m); total loss (dB) = α_d · L · LOG2DB
    const double alpha_d = ( M_PI * 1.0e9 * std::sqrt( 4.3 ) * 0.02 ) / TC::C0;
    const double expected_dB = alpha_d * ( 100.0 * TC::UNIT_MM ) * TC::LOG2DB;

    BOOST_TEST( expected_dB == 0.378, boost::test_tools::tolerance( 0.01 ) );
    BOOST_TEST( loss_d_e == expected_dB, boost::test_tools::tolerance( 0.03 ) );
}


BOOST_AUTO_TEST_CASE( ConductorLossIsPositive )
{
    COUPLED_STRIPLINE calc = MakeFixture();
    calc.Analyse();

    auto& results = calc.GetAnalysisResults();
    const double loss_c_e = results.at(TCP::ATTEN_COND_EVEN).first;
    const double loss_c_o = results.at(TCP::ATTEN_COND_ODD).first;

    BOOST_TEST( loss_c_e > 0.0 );
    BOOST_TEST( loss_c_o > 0.0 );

    // Odd-mode conductor loss is higher than even mode at the same geometry since Z0_o < Z0_e;
    // current density per conductor is higher in the odd mode.
    BOOST_TEST( loss_c_o > loss_c_e );
}


BOOST_AUTO_TEST_SUITE_END()


BOOST_AUTO_TEST_SUITE( CoupledStriplineTuningProfilePath )


namespace
{
// Mirrors the parameter set PANEL_SETUP_TUNING_PROFILE_INFO::calculate() builds in
// pcbnew/dialogs/panel_setup_tuning_profile_info.cpp.  COUPLED_STRIPLINE is not only a PCB
// Calculator model: the board-setup delay profile editor drives it to turn a target
// differential impedance into a suggested track width or gap.  Nothing exercised those two
// synthesis entry points, so this fixture reproduces the panel's exact call sequence.
//
// Asymmetric inner layer: 0.20 mm above the strip, 35 um copper, 0.30 mm below.  The offset
// puts the calculation on the Shelton image-method path rather than the centred fast path,
// which is the case the panel hits on any real non-symmetric stackup.
constexpr double TOP_DIELECTRIC = 0.20e-3;
constexpr double SIGNAL_THICKNESS = 35.0e-6;
constexpr double BOTTOM_DIELECTRIC = 0.30e-3;
constexpr double BOARD_EPSILONR = 4.3;
constexpr double TARGET_ZDIFF = 100.0;
constexpr double RHO_COPPER = 1.72e-8;


COUPLED_STRIPLINE MakeTuningProfileCalc( double aWidth, double aGap )
{
    const double totalH = TOP_DIELECTRIC + SIGNAL_THICKNESS + BOTTOM_DIELECTRIC;
    const double striplineA = TOP_DIELECTRIC + 0.5 * SIGNAL_THICKNESS;

    COUPLED_STRIPLINE calc;
    calc.SetParameter( TCP::Z0_E, TARGET_ZDIFF / 2.0 );
    calc.SetParameter( TCP::Z0_O, TARGET_ZDIFF / 2.0 );
    calc.SetParameter( TCP::Z_DIFF, TARGET_ZDIFF );
    calc.SetParameter( TCP::PHYS_WIDTH, aWidth );
    calc.SetParameter( TCP::PHYS_S, aGap );
    calc.SetParameter( TCP::T, SIGNAL_THICKNESS );
    calc.SetParameter( TCP::H, totalH );

    if( COUPLED_STRIPLINE::IsCenteredOffset( striplineA, totalH ) )
        calc.SetParameter( TCP::STRIPLINE_A, 0.0 );
    else
        calc.SetParameter( TCP::STRIPLINE_A, striplineA );

    calc.SetParameter( TCP::EPSILONR, BOARD_EPSILONR );
    calc.SetParameter( TCP::TAND, 0.02 );
    calc.SetParameter( TCP::MUR, 1.0 );
    calc.SetParameter( TCP::MURC, 1.0 );
    calc.SetParameter( TCP::ROUGH, 0.0 );
    calc.SetParameter( TCP::SIGMA, 1.0 / RHO_COPPER );
    calc.SetParameter( TCP::PHYS_LEN, 1.0 );
    calc.SetParameter( TCP::FREQUENCY, 1.0e9 );
    calc.SetParameter( TCP::ANG_L, 1.0 );
    return calc;
}
} // namespace


// CalculationType::WIDTH in the panel: solve PHYS_WIDTH against Z0_O with the gap held.
BOOST_AUTO_TEST_CASE( SolveWidthForTargetDiffImpedance )
{
    COUPLED_STRIPLINE calc = MakeTuningProfileCalc( 0.0, 0.20e-3 );

    BOOST_TEST( calc.Synthesize( SYNTHESIZE_OPTS::FIX_SPACING ) );

    const double W = calc.GetParameter( TCP::PHYS_WIDTH );
    BOOST_TEST( std::isfinite( W ) );
    BOOST_TEST( W > 0.0 );

    // The gap must come back untouched -- FIX_SPACING means exactly that.
    BOOST_TEST( calc.GetParameter( TCP::PHYS_S ) == 0.20e-3, boost::test_tools::tolerance( 1.0e-12 ) );

    // Re-analyse at the synthesised width and confirm the solver actually hit the target.
    calc.Analyse();
    BOOST_TEST( calc.GetParameter( TCP::Z_DIFF ) == TARGET_ZDIFF, boost::test_tools::tolerance( 0.01 ) );
}


// CalculationType::GAP in the panel: solve PHYS_S against Z0_O with the width held.
BOOST_AUTO_TEST_CASE( SolveGapForTargetDiffImpedance )
{
    COUPLED_STRIPLINE calc = MakeTuningProfileCalc( 0.15e-3, 0.0 );

    BOOST_TEST( calc.Synthesize( SYNTHESIZE_OPTS::FIX_WIDTH ) );

    const double S = calc.GetParameter( TCP::PHYS_S );
    BOOST_TEST( std::isfinite( S ) );
    BOOST_TEST( S > 0.0 );

    // The width must come back untouched -- FIX_WIDTH means exactly that.
    BOOST_TEST( calc.GetParameter( TCP::PHYS_WIDTH ) == 0.15e-3, boost::test_tools::tolerance( 1.0e-12 ) );

    calc.Analyse();
    BOOST_TEST( calc.GetParameter( TCP::Z_DIFF ) == TARGET_ZDIFF, boost::test_tools::tolerance( 0.01 ) );
}


// CalculationType::DELAY in the panel reads UNIT_PROP_DELAY_ODD.  Stripline is a homogeneous
// TEM structure, so calcDielectrics() sets e_eff_e = e_eff_o = eps_r and the delay follows
// from eps_r alone -- no elliptic integral participates.  Pinning the closed form here records
// that the reported propagation delay is independent of the conformal-mapping impedance path,
// so a change to the elliptic convention moves the suggested width and gap but leaves the
// timing numbers the delay profile is built on bit-identical.
BOOST_AUTO_TEST_CASE( PropagationDelayIsPermittivityOnly )
{
    COUPLED_STRIPLINE calc = MakeTuningProfileCalc( 0.15e-3, 0.20e-3 );
    calc.Analyse();

    auto& results = calc.GetAnalysisResults();

    const double delay_o = results.at( TCP::UNIT_PROP_DELAY_ODD ).first;
    const double delay_e = results.at( TCP::UNIT_PROP_DELAY_EVEN ).first;
    const double eps_o = results.at( TCP::EPSILON_EFF_ODD ).first;
    const double eps_e = results.at( TCP::EPSILON_EFF_EVEN ).first;
    const double expected = std::sqrt( BOARD_EPSILONR ) * ( 1.0e10 / 2.99e8 );

    BOOST_TEST( delay_o == expected, boost::test_tools::tolerance( 1.0e-12 ) );
    BOOST_TEST( delay_e == expected, boost::test_tools::tolerance( 1.0e-12 ) );

    // Homogeneous dielectric: both modes see eps_r exactly.
    BOOST_TEST( eps_o == BOARD_EPSILONR, boost::test_tools::tolerance( 1.0e-12 ) );
    BOOST_TEST( eps_e == BOARD_EPSILONR, boost::test_tools::tolerance( 1.0e-12 ) );
}


BOOST_AUTO_TEST_SUITE_END()
