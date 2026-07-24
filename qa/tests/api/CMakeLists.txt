# This program source code file is part of KiCad, a free EDA CAD application.
#
# Copyright (C) 2023 KiCad Developers, see AUTHORS.TXT for contributors.
#
# This program is free software: you can redistribute it and/or modify it
# under the terms of the GNU General Public License as published by the
# Free Software Foundation, either version 3 of the License, or (at your
# option) any later version.
#
# This program is distributed in the hope that it will be useful, but
# WITHOUT ANY WARRANTY; without even the implied warranty of
# MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU
# General Public License for more details.
#
# You should have received a copy of the GNU General Public License
# along with this program.  If not, see <https://www.gnu.org/licenses/>.

set( QA_API_SRCS
    test_api_module.cpp
    test_api_enums.cpp
    test_api_proto.cpp
    test_api_e2e.cpp
    test_api_e2e_sch.cpp
    test_api_handler_pcb.cpp
    test_api_handler_pcb_drc.cpp
    test_api_jobs.cpp
    test_api_wizards.cpp
    )

add_executable( qa_api
    # This is needed for the global mock objects
    ${CMAKE_SOURCE_DIR}/qa/mocks/kicad/common_mocks.cpp

    ${QA_API_SRCS}
    )

add_dependencies( qa_api pcbnew )

target_link_libraries( qa_api
    kiapi
    qa_utils
    qa_pcbnew_utils
    ${NNG_LIBRARY}
    pcbnew_kiface_objects
    3d-viewer
    connectivity
    pcbcommon
    pnsrouter
    gal
    common
    idf3
    markdown_lib
    ${PCBNEW_IO_LIBRARIES}
    ${wxWidgets_LIBRARIES}
    Boost::headers
    Boost::unit_test_framework
    ${PCBNEW_EXTRA_LIBS}    # -lrt must follow Boost
    )

target_include_directories( qa_api PRIVATE
    ${CMAKE_SOURCE_DIR}/include
    ${CMAKE_SOURCE_DIR}/common
    ${CMAKE_SOURCE_DIR}/qa/mocks/include
    ${CMAKE_SOURCE_DIR}/pcbnew
    ${CMAKE_CURRENT_SOURCE_DIR}
    ${NNG_INCLUDE_DIR}
    $<TARGET_PROPERTY:magic_enum,INTERFACE_INCLUDE_DIRECTORIES>
    )

target_compile_definitions( qa_api PRIVATE
    QA_KICAD_CLI_PATH="$<TARGET_FILE:kicad-cli>"
    )

kicad_add_boost_test( qa_api qa_api )

set_tests_properties( qa_api PROPERTIES TIMEOUT 180 )

setup_qa_env( qa_api )

# WI-1 (symbol-library authoring over IPC): API_HANDLER_SYMBOL's live-Symbol-Editor
# constructor path (CreateSymbolFrameContext(), used only when a SYMBOL_EDIT_FRAME is
# available) transitively pulls in the entire interactive Symbol Editor GUI/tool/dialog stack
# (SYMBOL_EDIT_FRAME's own implementation -> its tool registration -> shape/text/table property
# dialogs and search handlers). Several of those eeschema classes share an unqualified,
# non-namespaced name with a structurally-parallel-but-independent pcbnew class
# (DIALOG_TEXT_PROPERTIES, DIALOG_SHAPE_PROPERTIES, DIALOG_TABLE_PROPERTIES,
# DIALOG_TABLECELL_PROPERTIES, DIALOG_GLOBAL_EDIT_TEXT_AND_GRAPHICS(+_BASE),
# PANEL_SETUP_FORMATTING(+_BASE), the *_SEARCH_HANDLER family, SCH_SELECTION_TOOL's
# s_allowedActions vs PCB_SELECTION_TOOL's, sch_design_block_utils.cpp's checkOverwriteDb() vs
# pcb_design_block_utils.cpp's). Each pair links fine on its own because pcbnew and eeschema
# normally build as two separate loadable kiface plugins; linking pcbnew_kiface_objects and
# eeschema_kiface_objects into the *same* executable (as qa_api already does for pcbnew) makes
# these pre-existing, unrelated ODR collisions surface as duplicate-symbol link errors.
# Rather than rename ~13 shared-name classes/globals across both editors (invasive, unrelated
# to this WI) or stub out real SYMBOL_EDIT_FRAME methods for the test binary (a link-time
# hack), the WI-1 handler test gets its own executable that links eeschema_kiface_objects
# without pcbnew_kiface_objects, so the collision never arises.
set( QA_API_ESCHEMA_SRCS
    test_api_module_eeschema.cpp
    test_api_handler_symbol.cpp
    test_api_handler_sch.cpp
    )

add_executable( qa_api_eeschema
    ${CMAKE_SOURCE_DIR}/qa/mocks/kicad/common_mocks.cpp

    ${QA_API_ESCHEMA_SRCS}
    )

add_dependencies( qa_api_eeschema eeschema )

target_link_libraries( qa_api_eeschema
    kiapi
    qa_utils
    qa_schematic_utils
    ${NNG_LIBRARY}
    eeschema_kiface_objects
    common
    markdown_lib
    ${wxWidgets_LIBRARIES}
    Boost::headers
    Boost::unit_test_framework
    ${PCBNEW_EXTRA_LIBS}    # -lrt must follow Boost
    )

target_include_directories( qa_api_eeschema PRIVATE
    ${CMAKE_SOURCE_DIR}/include
    ${CMAKE_SOURCE_DIR}/common
    ${CMAKE_SOURCE_DIR}/qa/mocks/include
    ${CMAKE_SOURCE_DIR}/eeschema
    ${CMAKE_SOURCE_DIR}/qa
    ${CMAKE_CURRENT_SOURCE_DIR}
    ${NNG_INCLUDE_DIR}
    $<TARGET_PROPERTY:magic_enum,INTERFACE_INCLUDE_DIRECTORIES>
    )

kicad_add_boost_test( qa_api_eeschema qa_api_eeschema )

set_tests_properties( qa_api_eeschema PROPERTIES TIMEOUT 180 )

setup_qa_env( qa_api_eeschema )
