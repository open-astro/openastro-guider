# Copyright 2014-2015, Max Planck Society.
# All rights reserved.
#
# Redistribution and use in source and binary forms, with or without modification,
# are permitted provided that the following conditions are met:
#
# 1. Redistributions of source code must retain the above copyright notice,
#    this list of conditions and the following disclaimer.
#
# 2. Redistributions in binary form must reproduce the above copyright notice,
#    this list of conditions and the following disclaimer in the documentation
#    and/or other materials provided with the distribution.
#
# 3. Neither the name of the copyright holder nor the names of its contributors
#    may be used to endorse or promote products derived from this software without
#    specific prior written permission.
#
# THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS "AS IS" AND
# ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE IMPLIED
# WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE ARE DISCLAIMED.
# IN NO EVENT SHALL THE COPYRIGHT HOLDER OR CONTRIBUTORS BE LIABLE FOR ANY DIRECT,
# INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR CONSEQUENTIAL DAMAGES (INCLUDING,
# BUT NOT LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES; LOSS OF USE,
# DATA, OR PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND ON ANY THEORY OF
# LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT (INCLUDING NEGLIGENCE
# OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE OF THIS SOFTWARE, EVEN IF ADVISED
# OF THE POSSIBILITY OF SUCH DAMAGE.

# File created by Raffi Enficiaud

if(USE_SYSTEM_GTEST)
  cmake_minimum_required(VERSION 3.16)
else()
  # If the system gtest is not available (especially Windows and Mac
  # builds) gtest is incorporated using FetchContent which requires
  # cmake 3.24
  cmake_minimum_required(VERSION 3.24)
endif()

enable_language(C CXX)
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

if(COMMAND cmake_policy)
    cmake_policy(SET CMP0003 NEW)
    if(POLICY CMP0043)
      cmake_policy(SET CMP0043 NEW)
    endif()
endif()
if(POLICY CMP0135)
  cmake_policy(SET CMP0135 NEW)
endif()

# root directory of the project
set(PHD_PROJECT_ROOT_DIR ${CMAKE_SOURCE_DIR})
set(phd_src_dir ${PHD_PROJECT_ROOT_DIR}/src)

# Additional files in the workspace, To improve maintainability
add_custom_target(CmakeAdditionalFiles
  SOURCES
  ${PHD_PROJECT_ROOT_DIR}/thirdparty/thirdparty.cmake
  ${PHD_PROJECT_ROOT_DIR}/cmake_modules/FindCFITSIO.cmake
  ${PHD_PROJECT_ROOT_DIR}/cmake_modules/compiler_options.cmake
  ${PHD_PROJECT_ROOT_DIR}/cmake_modules/PHD2Version.cmake
  ${PHD_PROJECT_ROOT_DIR}/cmake_modules/PHD2Packaging.cmake)

# compiler options
include(cmake_modules/compiler_options.cmake)

# get_phd_version()
include(cmake_modules/PHD2Version.cmake)

# retrieves the version from version.md
get_phd_version()
set(PHD2_VERSION_CORE "${VERSION_MAJOR}.${VERSION_MINOR}.${VERSION_PATCH}")
set(PHD2_VERSION_SUFFIX "${VERSION_SUFFIX}")
set(PHD2_VERSION_FULL "${PHD2_VERSION_CORE}${PHD2_VERSION_SUFFIX}")
message(STATUS "PHD2 version '${PHD2_VERSION_FULL}' (from version.md)")

# Generate compile-time version macros from version.md
file(MAKE_DIRECTORY "${CMAKE_BINARY_DIR}/generated")
configure_file(
  ${PHD_PROJECT_ROOT_DIR}/cmake_modules/phd_version.h.in
  ${CMAKE_BINARY_DIR}/generated/phd_version.h
  @ONLY
)







#################################################################################
#
# general defines
if(UNIX AND NOT APPLE)
  if (CMAKE_INSTALL_PREFIX_INITIALIZED_TO_DEFAULT)
    set(CMAKE_INSTALL_PREFIX /usr CACHE PATH "PHD2 install path" FORCE)
  endif()
endif()

set(USE_FOLDERS TRUE)
set(BUILD_SHARED_LIBS FALSE)
set_property(GLOBAL PROPERTY USE_FOLDERS ON)



#################################################################################
#
# main project
# this should appear after setting the architecture
project(phd2)
enable_testing()


#################################################################################
#
# external libraries
# to be changed in add_subdirectory
include(thirdparty/thirdparty.cmake)



#################################################################################
#
# contributions

# PEC Guider, Max Planck Institute for Intelligent Systems, Tuebingen, Germany.
add_subdirectory(contributions/MPI_IS_gaussian_process tmp_gaussian_process)

# Unit tests (uses GTest fetched in thirdparty.cmake). Added BEFORE the
# global include_directories(${phd_src_dir}) below so test targets don't
# inherit src/ on their include path; tests/include/phd.h must shadow the
# real one for header substitution to work.
#
# PHD_BUILD_TESTS defaults ON so the packaging script (build-deb.sh) picks
# the suite up automatically. Pass -DPHD_BUILD_TESTS=OFF to skip building the
# test binaries.
option(PHD_BUILD_TESTS "Build PHD2 unit tests" ON)
if(PHD_BUILD_TESTS)
  add_subdirectory(tests)
endif()



#################################################################################
#
# Global include directories
include_directories(${phd_src_dir})
include_directories(${CMAKE_BINARY_DIR}/generated)
include_directories(${PHD_PROJECT_ROOT_DIR})



#################################################################################
#
# main project

if(KWIQGuider_PLATFORM_SRC)
  source_group(Cameras\\cam_KWIQGuider FILES ${KWIQGuider_PLATFORM_SRC})
endif()

set(cam_SRC
  ${phd_src_dir}/cam_alpaca.cpp
  ${phd_src_dir}/cam_alpaca.h
  ${phd_src_dir}/alpaca_client.cpp
  ${phd_src_dir}/alpaca_client.h
  ${phd_src_dir}/alpaca_request_limits.cpp
  ${phd_src_dir}/alpaca_request_limits.h
  ${phd_src_dir}/imaging_gear.cpp
  ${phd_src_dir}/imaging_gear.h
  ${phd_src_dir}/imaging_gear_alpaca.cpp
  ${phd_src_dir}/imaging_gear_alpaca.h
  ${phd_src_dir}/imaging_gear_poller.cpp
  ${phd_src_dir}/imaging_gear_poller.h
  ${phd_src_dir}/connect_request.cpp
  ${phd_src_dir}/connect_request.h
  ${phd_src_dir}/gear_selection.cpp
  ${phd_src_dir}/gear_selection.h
  ${phd_src_dir}/gear_session.cpp
  ${phd_src_dir}/gear_session.h
  ${phd_src_dir}/steady_timer.cpp
  ${phd_src_dir}/steady_timer.h
  ${phd_src_dir}/connect_retry.cpp
  ${phd_src_dir}/connect_retry.h
  ${phd_src_dir}/connect_probe.cpp
  ${phd_src_dir}/connect_probe.h
  ${phd_src_dir}/restore_calibration.cpp
  ${phd_src_dir}/restore_calibration.h
  ${phd_src_dir}/atomic_file_write.cpp
  ${phd_src_dir}/atomic_file_write.h
  ${phd_src_dir}/pulse_wait.cpp
  ${phd_src_dir}/pulse_wait.h
  ${phd_src_dir}/log_limits.cpp
  ${phd_src_dir}/log_limits.h
  ${phd_src_dir}/guide_rate_probe.cpp
  ${phd_src_dir}/guide_rate_probe.h
  ${phd_src_dir}/capture_cleanup.cpp
  ${phd_src_dir}/capture_cleanup.h
  ${phd_src_dir}/capture_failure.cpp
  ${phd_src_dir}/camera_reconnect.h
  ${phd_src_dir}/capture_failure.h
  ${phd_src_dir}/instance_lock.cpp
  ${phd_src_dir}/instance_lock.h
  ${phd_src_dir}/jsonrpc_request.cpp
  ${phd_src_dir}/jsonrpc_request.h
  ${phd_src_dir}/alpaca_gain.cpp
  ${phd_src_dir}/alpaca_gain.h
  ${phd_src_dir}/alpaca_frame.cpp
  ${phd_src_dir}/alpaca_frame.h
  ${phd_src_dir}/alpaca_poll.cpp
  ${phd_src_dir}/alpaca_poll.h
  ${phd_src_dir}/exposure_abort.cpp
  ${phd_src_dir}/exposure_abort.h
  ${phd_src_dir}/variable_delay.cpp
  ${phd_src_dir}/variable_delay.h
  ${phd_src_dir}/exposure_choice.cpp
  ${phd_src_dir}/exposure_choice.h
  ${phd_src_dir}/alpaca_errors.cpp
  ${phd_src_dir}/alpaca_errors.h
  ${phd_src_dir}/alpaca_discovery.cpp
  ${phd_src_dir}/alpaca_discovery.h
  ${phd_src_dir}/scope_alpaca.h
  ${phd_src_dir}/scope_alpaca.cpp

  ${phd_src_dir}/camera.cpp
  ${phd_src_dir}/camera.h
  ${phd_src_dir}/cameras.h
)

source_group(Cameras FILES ${cam_SRC})

set(scopes_SRC
  ${phd_src_dir}/calibration_adjust.cpp
  ${phd_src_dir}/calibration_adjust.h
  ${phd_src_dir}/calibration_codec.cpp
  ${phd_src_dir}/calibration_codec.h
  ${phd_src_dir}/calibration_fit.cpp
  ${phd_src_dir}/calibration_fit.h
  ${phd_src_dir}/calibration_run.cpp
  ${phd_src_dir}/calibration_run.h
  ${phd_src_dir}/calibration_sanity.cpp
  ${phd_src_dir}/calibration_sanity.h
  ${phd_src_dir}/calibration_transform.cpp
  ${phd_src_dir}/calibration_transform.h
  ${phd_src_dir}/guide_move_plan.cpp
  ${phd_src_dir}/guide_move_plan.h
  ${phd_src_dir}/mount.cpp
  ${phd_src_dir}/mount.h
  ${phd_src_dir}/scope.cpp
  ${phd_src_dir}/scope.h
  ${phd_src_dir}/scopes.h
  ${phd_src_dir}/stepguider.cpp
  ${phd_src_dir}/stepguider.h
  ${phd_src_dir}/stepguiders.h
)

source_group(Scopes FILES ${scopes_SRC})

set(guiding_SRC
  ${phd_src_dir}/backlash_comp.cpp
  ${phd_src_dir}/backlash_comp.h
  ${phd_src_dir}/backlash_measure.cpp
  ${phd_src_dir}/backlash_measure.h
  ${phd_src_dir}/guide_algorithm_hysteresis.cpp
  ${phd_src_dir}/guide_algorithm_hysteresis.h
  ${phd_src_dir}/guide_algorithm_gaussian_process.cpp # MPI.IS PEC Guider: requires link to the GP target (contrib)
  ${phd_src_dir}/guide_algorithm_gaussian_process.h
  ${phd_src_dir}/guide_algorithm_gp_params.cpp
  ${phd_src_dir}/guide_algorithm_gp_params.h
  ${phd_src_dir}/guide_algorithm_identity.cpp
  ${phd_src_dir}/guide_algorithm_identity.h
  ${phd_src_dir}/guide_algorithm_kernels.cpp
  ${phd_src_dir}/guide_algorithm_kernels.h
  ${phd_src_dir}/guide_algorithm_lowpass.cpp
  ${phd_src_dir}/guide_algorithm_lowpass.h
  ${phd_src_dir}/guide_algorithm_lowpass_math.cpp
  ${phd_src_dir}/guide_algorithm_lowpass_math.h
  ${phd_src_dir}/guide_algorithm_lowpass2.cpp
  ${phd_src_dir}/guide_algorithm_lowpass2.h
  ${phd_src_dir}/guide_algorithm_resistswitch.cpp
  ${phd_src_dir}/guide_algorithm_resistswitch.h
  ${phd_src_dir}/guide_algorithm_zfilter.cpp
  ${phd_src_dir}/guide_algorithm_zfilter.h
  ${phd_src_dir}/guide_algorithm.cpp
  ${phd_src_dir}/guide_algorithm.h
  ${phd_src_dir}/guide_algorithms.h
  ${phd_src_dir}/edge_allowance.cpp
  ${phd_src_dir}/edge_allowance.h
  ${phd_src_dir}/monotonic_timers.cpp
  ${phd_src_dir}/monotonic_timers.h
  ${phd_src_dir}/frame_reject.cpp
  ${phd_src_dir}/frame_reject.h
  ${phd_src_dir}/guide_distance_tracker.cpp
  ${phd_src_dir}/guide_distance_tracker.h
  ${phd_src_dir}/guider_multistar.cpp
  ${phd_src_dir}/guider_multistar.h
  ${phd_src_dir}/multistar_refine.cpp
  ${phd_src_dir}/multistar_refine.h
  ${phd_src_dir}/guider.cpp
  ${phd_src_dir}/guider.h
  ${phd_src_dir}/guider_state.h
  ${phd_src_dir}/guider_state_machine.cpp
  ${phd_src_dir}/guider_state_machine.h
  ${phd_src_dir}/guiders.h
  ${phd_src_dir}/zfilterfactory.cpp
  ${phd_src_dir}/zfilterfactory.h
)
source_group(Guiding FILES ${guiding_SRC})

set(phd2_SRC

  ${phd_src_dir}/calstep_dialog.cpp
  ${phd_src_dir}/calstep_dialog.h
  ${phd_src_dir}/calstep_math.cpp
  ${phd_src_dir}/calstep_math.h
  ${phd_src_dir}/circbuf.h
  ${phd_src_dir}/image_scale.h

  ${phd_src_dir}/debuglog.cpp
  ${phd_src_dir}/debuglog.h
  ${phd_src_dir}/equipment_manager.cpp
  ${phd_src_dir}/equipment_manager.h
  ${phd_src_dir}/event_server.cpp
  ${phd_src_dir}/event_server.h

  ${phd_src_dir}/fitsiowrap.cpp
  ${phd_src_dir}/fitsiowrap.h

  ${phd_src_dir}/gear_simulator.h
  ${phd_src_dir}/gear_simulator.cpp
  ${phd_src_dir}/guide_history.cpp
  ${phd_src_dir}/guide_history.h
  ${phd_src_dir}/guiding_assistant.cpp
  ${phd_src_dir}/guiding_assistant.h
  ${phd_src_dir}/guiding_assistant_math.cpp
  ${phd_src_dir}/guiding_assistant_math.h
  ${phd_src_dir}/guidinglog.cpp
  ${phd_src_dir}/guidinglog.h
  ${phd_src_dir}/guiding_stats.cpp
  ${phd_src_dir}/guiding_stats.h
  ${phd_src_dir}/image_math.cpp
  ${phd_src_dir}/image_math.h
  ${phd_src_dir}/bad_pixels.cpp
  ${phd_src_dir}/bad_pixels.h
  ${phd_src_dir}/bin_pixels.h
  ${phd_src_dir}/imagelogger.cpp
  ${phd_src_dir}/imagelogger.h
  ${phd_src_dir}/json_parser.cpp
  ${phd_src_dir}/json_parser.h
  ${phd_src_dir}/logger.cpp
  ${phd_src_dir}/logger.h
  ${phd_src_dir}/dither_random.cpp
  ${phd_src_dir}/dither_random.h
  ${phd_src_dir}/myframe.cpp
  ${phd_src_dir}/myframe.h
  ${phd_src_dir}/myframe_events.cpp
  ${phd_src_dir}/phd.cpp
  ${phd_src_dir}/phd.h
  ${phd_src_dir}/phdconfig.cpp
  ${phd_src_dir}/phdconfig.h
  ${phd_src_dir}/phdcontrol.cpp
  ${phd_src_dir}/phdcontrol.h
  ${phd_src_dir}/controller_host.cpp
  ${phd_src_dir}/controller_host.h
  ${phd_src_dir}/settle_frame.cpp
  ${phd_src_dir}/settle_frame.h
  ${phd_src_dir}/settle_tracker.cpp
  ${phd_src_dir}/settle_tracker.h
  ${phd_src_dir}/point.h

  # rotators
  ${phd_src_dir}/rotators.h

  ${phd_src_dir}/rotator.cpp
  ${phd_src_dir}/rotator.h

  ${phd_src_dir}/rotator_angle.cpp
  ${phd_src_dir}/rotator_angle.h
  ${phd_src_dir}/rotator_alpaca.cpp
  ${phd_src_dir}/rotator_alpaca.h



  ${phd_src_dir}/serialport.cpp
  ${phd_src_dir}/serialport.h
  ${phd_src_dir}/serialport_loopback.cpp
  ${phd_src_dir}/serialport_loopback.h
  ${phd_src_dir}/serialport_posix.cpp
  ${phd_src_dir}/serialport_posix.h
  ${phd_src_dir}/serialports.h
  ${phd_src_dir}/socket_server.cpp
  ${phd_src_dir}/socket_server.h

  ${phd_src_dir}/star.cpp
  ${phd_src_dir}/star.h
  ${phd_src_dir}/star_find_core.cpp
  ${phd_src_dir}/star_find_core.h
  ${phd_src_dir}/image_stretch.cpp
  ${phd_src_dir}/image_stretch.h
  ${phd_src_dir}/jpeg_encode.cpp
  ${phd_src_dir}/jpeg_encode.h
  ${phd_src_dir}/usImage.cpp
  ${phd_src_dir}/usImage.h
  ${phd_src_dir}/worker_thread.cpp
  ${phd_src_dir}/worker_thread.h
)

source_group(src FILES ${phd2_SRC})

## #########################
## Unix
if(UNIX AND NOT APPLE)

  add_executable(
    phd2
    ${scopes_SRC}
    ${cam_SRC}
    ${guiding_SRC}
    ${phd2_SRC}
  )

  find_package( OpenCV REQUIRED )

  target_link_libraries(phd2 ${OpenCV_LIBS})

  set_target_properties(
    phd2
    PROPERTIES
      OUTPUT_NAME phd2.bin
  )

else()
  message(FATAL_ERROR "Unsupported platform")
endif()

if(PHD_EXTERNAL_PROJECT_DEPENDENCIES)
  add_dependencies(phd2 ${PHD_EXTERNAL_PROJECT_DEPENDENCIES})
endif()

# properties of the project common to all platforms
# wxUSE_GUI=0 (#115 S8.3): phd2 is a wxAppConsole linking wxBase and wxNet only, so the wx headers must not declare
# the GUI classes (wxCommandEvent, wxWindow, ...); a GUI use is then a compile error, not a link one
target_compile_definitions(phd2 PRIVATE "${wxWidgets_DEFINITIONS}" "HAVE_TYPE_TRAITS" "wxUSE_GUI=0")
target_compile_options(phd2 PRIVATE "${wxWidgets_CXX_FLAGS};")
target_include_directories(phd2 PRIVATE ${wxWidgets_INCLUDE_DIRS})

foreach(lib ${PHD_LINK_EXTERNAL_DEBUG})
  target_link_libraries(phd2 debug ${lib})
endforeach()

foreach(lib ${PHD_LINK_EXTERNAL_RELEASE})
  target_link_libraries(phd2 optimized ${lib})
endforeach()

target_link_libraries(phd2
                      GPGuider # GP Guider (pulls in MPIIS_GP and MPIIS_GP_TOOLS transitively)
                      ${PHD_LINK_EXTERNAL})

################################################################
#
# Installation and packaging
#
include(cmake_modules/PHD2Packaging.cmake)
