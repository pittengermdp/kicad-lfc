/*
 * This program source code file is part of KiCad, a free EDA CAD application.
 *
 * Copyright (C) 2024 Jon Evans <jon@craftyjon.com>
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

#include <boost/test/unit_test.hpp>
#include <import_export.h>
#include <qa_utils/api_test_utils.h>
#include <qa_utils/wx_utils/wx_assert.h>
#include <pcbnew_utils/board_test_utils.h>
#include <settings/settings_manager.h>

#include <api/board/board_types.pb.h>

#include <board.h>
#include <footprint.h>
#include <pad.h>
#include <pcb_barcode.h>
#include <pcb_dimension.h>
#include <pcb_reference_image.h>
#include <pcb_track.h>
#include <zone.h>


BOOST_AUTO_TEST_SUITE( ApiProto )

struct PROTO_TEST_FIXTURE
{
    PROTO_TEST_FIXTURE()
    { }

    SETTINGS_MANAGER       m_settingsManager;
    std::unique_ptr<BOARD> m_board;
};


BOOST_FIXTURE_TEST_CASE( BoardTypes, PROTO_TEST_FIXTURE )
{
    KI_TEST::LoadBoard( m_settingsManager, "api_kitchen_sink", m_board );

    int barcodeCount = 0;
    int referenceImageCount = 0;

    for( PCB_TRACK* track : m_board->Tracks() )
    {
        switch( track->Type() )
        {
        case PCB_TRACE_T:
            testProtoFromKiCadObject<kiapi::board::types::Track>( track, m_board.get() );
            break;

        case PCB_ARC_T:
            testProtoFromKiCadObject<kiapi::board::types::Arc>( static_cast<PCB_ARC*>( track ),
                                                                m_board.get() );
            break;

        case PCB_VIA_T:
            // Vias are not strict-checked at the moment because m_zoneLayerOverrides is not
            // currently exposed to the API
            // TODO(JE) enable strict when fixed
            testProtoFromKiCadObject<kiapi::board::types::Via>( static_cast<PCB_VIA*>( track ),
                                                                m_board.get(), false );
            break;

        default:
            wxFAIL;
        }
    }

    for( FOOTPRINT* footprint : m_board->Footprints() )
        testProtoFromKiCadObject<kiapi::board::types::FootprintInstance>( footprint, m_board.get() );

    for( ZONE* zone : m_board->Zones() )
        testProtoFromKiCadObject<kiapi::board::types::Zone>( zone, m_board.get() );

    for( BOARD_ITEM* item : m_board->Drawings() )
    {
        switch( item->Type() )
        {
        case PCB_DIM_ALIGNED_T:
            testProtoFromKiCadObject<kiapi::board::types::Dimension>(
                    static_cast<PCB_DIM_ALIGNED*>( item ), m_board.get() );
            break;

        case PCB_DIM_ORTHOGONAL_T:
            testProtoFromKiCadObject<kiapi::board::types::Dimension>(
                    static_cast<PCB_DIM_ORTHOGONAL*>( item ), m_board.get() );
            break;

        case PCB_DIM_CENTER_T:
            testProtoFromKiCadObject<kiapi::board::types::Dimension>(
                    static_cast<PCB_DIM_CENTER*>( item ), m_board.get() );
            break;

        case PCB_DIM_LEADER_T:
            testProtoFromKiCadObject<kiapi::board::types::Dimension>(
                    static_cast<PCB_DIM_LEADER*>( item ), m_board.get() );
            break;

        case PCB_DIM_RADIAL_T:
            testProtoFromKiCadObject<kiapi::board::types::Dimension>(
                    static_cast<PCB_DIM_RADIAL*>( item ), m_board.get() );
            break;

        case PCB_BARCODE_T:
            testProtoFromKiCadObject<kiapi::board::types::Barcode>(
                    static_cast<PCB_BARCODE*>( item ), m_board.get() );
            ++barcodeCount;
            break;

        case PCB_REFERENCE_IMAGE_T:
            testProtoFromKiCadObject<kiapi::board::types::ReferenceImage>(
                    static_cast<PCB_REFERENCE_IMAGE*>( item ), m_board.get() );
            ++referenceImageCount;
            break;

        default: break;
        }
        // TODO(JE) Shapes

        // TODO(JE) Text
    }

    BOOST_CHECK_GT( barcodeCount, 0 );
    BOOST_CHECK_GT( referenceImageCount, 0 );
}


BOOST_FIXTURE_TEST_CASE( Padstacks, PROTO_TEST_FIXTURE )
{
    KI_TEST::LoadBoard( m_settingsManager, "padstacks", m_board );

    for( PCB_TRACK* track : m_board->Tracks() )
    {
        switch( track->Type() )
        {
        case PCB_VIA_T:
            // Vias are not strict-checked at the moment because m_zoneLayerOverrides is not
            // currently exposed to the API
            // TODO(JE) enable strict when fixed
            testProtoFromKiCadObject<kiapi::board::types::Via>( static_cast<PCB_VIA*>( track ),
                                                                m_board.get(), false );
            break;

        default:
            wxFAIL;
        }
    }

    for( FOOTPRINT* footprint : m_board->Footprints() )
        testProtoFromKiCadObject<kiapi::board::types::FootprintInstance>( footprint, m_board.get() );
}

/**
 * Round-trip a copper-thieving zone through the protobuf API.  The shared
 * testProtoFromKiCadObject helper relies on ZONE::operator==, which by
 * existing precedent does not compare fill-mode or hatch/thieving fields,
 * so we hand-check every thieving field plus the netless invariant.
 */
BOOST_FIXTURE_TEST_CASE( CopperThievingZoneRoundTrip, PROTO_TEST_FIXTURE )
{
    m_board = std::make_unique<BOARD>();

    ZONE* zone = new ZONE( m_board.get() );
    zone->SetLayer( F_Cu );
    zone->AppendCorner( VECTOR2I( 0, 0 ), -1 );
    zone->AppendCorner( VECTOR2I( pcbIUScale.mmToIU( 5 ), 0 ), -1 );
    zone->AppendCorner( VECTOR2I( pcbIUScale.mmToIU( 5 ), pcbIUScale.mmToIU( 5 ) ), -1 );
    zone->AppendCorner( VECTOR2I( 0, pcbIUScale.mmToIU( 5 ) ), -1 );
    zone->SetFillMode( ZONE_FILL_MODE::COPPER_THIEVING );

    THIEVING_SETTINGS thieving;
    thieving.pattern      = THIEVING_PATTERN::SQUARES;
    thieving.element_size = pcbIUScale.mmToIU( 0.75 );
    thieving.gap        = pcbIUScale.mmToIU( 2.0 );
    thieving.line_width   = pcbIUScale.mmToIU( 0.4 );
    thieving.stagger      = true;
    thieving.orientation     = EDA_ANGLE( 15.0, DEGREES_T );
    zone->SetThievingSettings( thieving );

    m_board->Add( zone );

    google::protobuf::Any any;
    BOOST_REQUIRE_NO_THROW( zone->Serialize( any ) );

    kiapi::board::types::Zone proto;
    BOOST_REQUIRE( any.UnpackTo( &proto ) );
    BOOST_REQUIRE( proto.has_copper_settings() );
    BOOST_REQUIRE( proto.copper_settings().has_thieving_settings() );

    std::unique_ptr<ZONE> roundTripped = std::make_unique<ZONE>( m_board.get() );
    BOOST_REQUIRE( roundTripped->Deserialize( any ) );

    BOOST_CHECK( roundTripped->GetFillMode() == ZONE_FILL_MODE::COPPER_THIEVING );
    // A board with no netinfo list returns GetNetCode() == -1 for an unbound zone.
    // The invariant we want is "no real net assigned"; netcode > 0 would mean a leak.
    BOOST_CHECK_LE( roundTripped->GetNetCode(), 0 );

    const THIEVING_SETTINGS& loaded = roundTripped->GetThievingSettings();
    BOOST_CHECK( loaded.pattern == THIEVING_PATTERN::SQUARES );
    BOOST_CHECK_EQUAL( loaded.element_size, thieving.element_size );
    BOOST_CHECK_EQUAL( loaded.gap, thieving.gap );
    BOOST_CHECK_EQUAL( loaded.line_width, thieving.line_width );
    BOOST_CHECK_EQUAL( loaded.stagger, true );
    BOOST_CHECK( loaded.orientation == EDA_ANGLE( 15.0, DEGREES_T ) );
}


/**
 * Moving a footprint over the API means editing FootprintInstance::position and sending the
 * message back.  The definition items travel in absolute board coordinates, so without the
 * anchor there is no way for KiCad to tell that they belong to the footprint's *old* origin,
 * and the pads stay behind while the origin walks off -- which silently destroys the footprint.
 *
 * This checks the three behaviours the anchor has to provide:
 *   1. an unmodified round-trip leaves everything exactly where it was;
 *   2. a position-only edit carries the pads along with the origin;
 *   3. a message with no anchor keeps the historical take-coordinates-literally behaviour.
 */
BOOST_FIXTURE_TEST_CASE( FootprintPositionOnlyMove, PROTO_TEST_FIXTURE )
{
    m_board = std::make_unique<BOARD>();

    const VECTOR2I origin( pcbIUScale.mmToIU( 100 ), pcbIUScale.mmToIU( 50 ) );
    const VECTOR2I padOffset( pcbIUScale.mmToIU( 0.51 ), 0 );

    FOOTPRINT* footprint = new FOOTPRINT( m_board.get() );
    footprint->SetPosition( origin );

    PAD* pad = new PAD( footprint );
    pad->SetNumber( wxT( "1" ) );
    pad->SetPosition( origin + padOffset );
    footprint->Add( pad, ADD_MODE::APPEND );

    m_board->Add( footprint );

    BOOST_REQUIRE_EQUAL( footprint->Pads().size(), 1 );
    BOOST_REQUIRE( footprint->Pads()[0]->GetPosition() == origin + padOffset );

    google::protobuf::Any any;
    BOOST_REQUIRE_NO_THROW( footprint->Serialize( any ) );

    kiapi::board::types::FootprintInstance proto;
    BOOST_REQUIRE( any.UnpackTo( &proto ) );

    // Serialize must record the frame the items were written in.
    BOOST_REQUIRE( proto.definition().has_anchor() );
    BOOST_CHECK_EQUAL( proto.definition().anchor().x_nm(), origin.x );
    BOOST_CHECK_EQUAL( proto.definition().anchor().y_nm(), origin.y );

    // 1. Untouched round-trip: nothing moves.
    {
        std::unique_ptr<FOOTPRINT> unchanged = std::make_unique<FOOTPRINT>( m_board.get() );
        BOOST_REQUIRE( unchanged->Deserialize( any ) );
        BOOST_REQUIRE_EQUAL( unchanged->Pads().size(), 1 );
        BOOST_CHECK( unchanged->GetPosition() == origin );
        BOOST_CHECK( unchanged->Pads()[0]->GetPosition() == origin + padOffset );
    }

    // 2. Position-only edit: the pad follows the origin.
    {
        const VECTOR2I moved = origin + VECTOR2I( pcbIUScale.mmToIU( 5 ), pcbIUScale.mmToIU( -3 ) );

        kiapi::board::types::FootprintInstance edited = proto;
        edited.mutable_position()->set_x_nm( moved.x );
        edited.mutable_position()->set_y_nm( moved.y );

        google::protobuf::Any editedAny;
        BOOST_REQUIRE( editedAny.PackFrom( edited ) );

        std::unique_ptr<FOOTPRINT> result = std::make_unique<FOOTPRINT>( m_board.get() );
        BOOST_REQUIRE( result->Deserialize( editedAny ) );
        BOOST_REQUIRE_EQUAL( result->Pads().size(), 1 );

        BOOST_CHECK( result->GetPosition() == moved );
        BOOST_CHECK( result->Pads()[0]->GetPosition() == moved + padOffset );

        // The pad's offset from its own origin is what actually matters -- that is the quantity
        // the corruption destroyed.
        BOOST_CHECK( result->Pads()[0]->GetPosition() - result->GetPosition() == padOffset );
    }

    // 3. No anchor: item coordinates are taken literally, as they always were.
    {
        const VECTOR2I moved = origin + VECTOR2I( pcbIUScale.mmToIU( 5 ), 0 );

        kiapi::board::types::FootprintInstance legacy = proto;
        legacy.mutable_definition()->clear_anchor();
        legacy.mutable_position()->set_x_nm( moved.x );
        legacy.mutable_position()->set_y_nm( moved.y );

        google::protobuf::Any legacyAny;
        BOOST_REQUIRE( legacyAny.PackFrom( legacy ) );

        std::unique_ptr<FOOTPRINT> result = std::make_unique<FOOTPRINT>( m_board.get() );
        BOOST_REQUIRE( result->Deserialize( legacyAny ) );
        BOOST_REQUIRE_EQUAL( result->Pads().size(), 1 );

        BOOST_CHECK( result->GetPosition() == moved );
        BOOST_CHECK( result->Pads()[0]->GetPosition() == origin + padOffset );
    }
}


/**
 * Turning a footprint over the API means editing FootprintInstance::orientation and sending the
 * message back.  The anchor makes a position-only edit work, but it names only an origin, so an
 * orientation-only edit had nothing to reconcile against: SetOrientationDegrees() ran before the
 * pads were torn down and rebuilt, and the rebuilt pads carried the absolute coordinates the
 * client had read.  The transform said the part had turned and every piece of copper stayed put.
 *
 * The 180-degree case is used deliberately.  It is the one angle where no sign or handedness
 * convention can hide a wrong answer -- the pad has to end up on the opposite side of its own
 * origin -- so the check cannot pass by agreeing with the code it is testing.
 *
 * This checks the three behaviours the anchor orientation has to provide, matching the anchor's:
 *   1. an unmodified round-trip leaves everything exactly where it was;
 *   2. an orientation-only edit carries the pads, and their own angles, around the origin;
 *   3. a message with no anchor orientation keeps the historical leave-the-items-alone behaviour.
 */
BOOST_FIXTURE_TEST_CASE( FootprintOrientationOnlyRotate, PROTO_TEST_FIXTURE )
{
    m_board = std::make_unique<BOARD>();

    const VECTOR2I  origin( pcbIUScale.mmToIU( 100 ), pcbIUScale.mmToIU( 50 ) );
    const VECTOR2I  padOffset( pcbIUScale.mmToIU( 4.75 ), pcbIUScale.mmToIU( -3.3 ) );
    const EDA_ANGLE padAngle( 30.0, DEGREES_T );

    FOOTPRINT* footprint = new FOOTPRINT( m_board.get() );
    footprint->SetPosition( origin );
    footprint->SetOrientation( ANGLE_180 );

    PAD* pad = new PAD( footprint );
    pad->SetNumber( wxT( "1" ) );
    footprint->Add( pad, ADD_MODE::APPEND );
    pad->SetPosition( origin + padOffset );
    pad->SetFPRelativeOrientation( padAngle );

    m_board->Add( footprint );

    BOOST_REQUIRE_EQUAL( footprint->Pads().size(), 1 );
    BOOST_REQUIRE( footprint->Pads()[0]->GetPosition() == origin + padOffset );

    google::protobuf::Any any;
    BOOST_REQUIRE_NO_THROW( footprint->Serialize( any ) );

    kiapi::board::types::FootprintInstance proto;
    BOOST_REQUIRE( any.UnpackTo( &proto ) );

    // Serialize must record the angle the items were written at, not just the origin.
    BOOST_REQUIRE( proto.definition().has_anchor_orientation() );
    BOOST_CHECK_CLOSE( proto.definition().anchor_orientation().value_degrees(), 180.0, 1e-9 );

    // 1. Untouched round-trip: nothing turns.
    {
        std::unique_ptr<FOOTPRINT> unchanged = std::make_unique<FOOTPRINT>( m_board.get() );
        BOOST_REQUIRE( unchanged->Deserialize( any ) );
        BOOST_REQUIRE_EQUAL( unchanged->Pads().size(), 1 );
        BOOST_CHECK( unchanged->GetOrientation() == ANGLE_180 );
        BOOST_CHECK( unchanged->Pads()[0]->GetPosition() == origin + padOffset );
        BOOST_CHECK( unchanged->Pads()[0]->GetFPRelativeOrientation() == padAngle );
    }

    // 2. Orientation-only edit: the pad swings to the far side of the origin.
    {
        kiapi::board::types::FootprintInstance edited = proto;
        edited.mutable_orientation()->set_value_degrees( 0.0 );

        google::protobuf::Any editedAny;
        BOOST_REQUIRE( editedAny.PackFrom( edited ) );

        std::unique_ptr<FOOTPRINT> result = std::make_unique<FOOTPRINT>( m_board.get() );
        BOOST_REQUIRE( result->Deserialize( editedAny ) );
        BOOST_REQUIRE_EQUAL( result->Pads().size(), 1 );

        BOOST_CHECK( result->GetOrientation() == ANGLE_0 );
        BOOST_CHECK( result->GetPosition() == origin );
        BOOST_CHECK( result->Pads()[0]->GetPosition() == origin - padOffset );

        // The pad's angle is part of the same frame and has to make the trip with it: its
        // footprint-relative value is a library property and must come out untouched.
        BOOST_CHECK( result->Pads()[0]->GetFPRelativeOrientation() == padAngle );
    }

    // 3. No anchor orientation: the items are left exactly as they arrived, as they always were.
    {
        kiapi::board::types::FootprintInstance legacy = proto;
        legacy.mutable_definition()->clear_anchor_orientation();
        legacy.mutable_orientation()->set_value_degrees( 0.0 );

        google::protobuf::Any legacyAny;
        BOOST_REQUIRE( legacyAny.PackFrom( legacy ) );

        std::unique_ptr<FOOTPRINT> result = std::make_unique<FOOTPRINT>( m_board.get() );
        BOOST_REQUIRE( result->Deserialize( legacyAny ) );
        BOOST_REQUIRE_EQUAL( result->Pads().size(), 1 );

        BOOST_CHECK( result->GetOrientation() == ANGLE_0 );
        BOOST_CHECK( result->Pads()[0]->GetPosition() == origin + padOffset );
    }
}


/**
 * A multi-unit footprint records which pads belong to which unit of the schematic symbol it was
 * made for.  That is design intent, not derived data -- nothing reconstructs it -- so it has to
 * survive a round trip through the API or every footprint updated over IPC silently loses it.
 */
BOOST_FIXTURE_TEST_CASE( FootprintUnitInfoRoundTrip, PROTO_TEST_FIXTURE )
{
    m_board = std::make_unique<BOARD>();

    FOOTPRINT* footprint = new FOOTPRINT( m_board.get() );

    FOOTPRINT::FP_UNIT_INFO unitA;
    unitA.m_unitName = wxT( "A" );
    unitA.m_pins = { wxT( "1" ), wxT( "2" ) };

    FOOTPRINT::FP_UNIT_INFO unitB;
    unitB.m_unitName = wxT( "B" );
    unitB.m_pins = { wxT( "3" ) };

    footprint->SetUnitInfo( { unitA, unitB } );
    m_board->Add( footprint );

    google::protobuf::Any any;
    BOOST_REQUIRE_NO_THROW( footprint->Serialize( any ) );

    kiapi::board::types::FootprintInstance proto;
    BOOST_REQUIRE( any.UnpackTo( &proto ) );
    BOOST_REQUIRE_EQUAL( proto.definition().units_size(), 2 );

    std::unique_ptr<FOOTPRINT> result = std::make_unique<FOOTPRINT>( m_board.get() );
    BOOST_REQUIRE( result->Deserialize( any ) );

    const std::vector<FOOTPRINT::FP_UNIT_INFO>& units = result->GetUnitInfo();
    BOOST_REQUIRE_EQUAL( units.size(), 2 );

    BOOST_CHECK_EQUAL( units[0].m_unitName.ToStdString(), "A" );
    BOOST_REQUIRE_EQUAL( units[0].m_pins.size(), 2 );
    BOOST_CHECK_EQUAL( units[0].m_pins[0].ToStdString(), "1" );
    BOOST_CHECK_EQUAL( units[0].m_pins[1].ToStdString(), "2" );

    BOOST_CHECK_EQUAL( units[1].m_unitName.ToStdString(), "B" );
    BOOST_REQUIRE_EQUAL( units[1].m_pins.size(), 1 );
    BOOST_CHECK_EQUAL( units[1].m_pins[0].ToStdString(), "3" );

    // Deserialize must replace the unit list, not append to it -- otherwise repeated updates of
    // the same footprint accumulate duplicates.
    BOOST_REQUIRE( result->Deserialize( any ) );
    BOOST_CHECK_EQUAL( result->GetUnitInfo().size(), 2 );
}


BOOST_AUTO_TEST_SUITE_END()
