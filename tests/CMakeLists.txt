# Unit tests for PHD2 fork
#
# Strategy: most production .cpp files include "phd.h", which transitively
# pulls in wxFrame/Mount/MyFrame and most of the project. To keep test
# binaries small and the test surface focused, we use header substitution:
# tests/include/ comes first on the include path, so production .cpp files
# doing `#include "phd.h"` land on tests/include/phd.h — a minimal header
# that brings in the std/C headers production code expects but skips the
# wx/Mount/MyFrame mountain. The real production .cpp files compile
# unmodified.
#
# Pure-data files (json_parser.cpp) just need the std headers and that's
# the end of the story. Heavier tests (guide algorithms) include
# test_phd_full.h on top, which layers on stub Mount/MyFrame/Debug.

set(PHD_TESTS_DIR ${CMAKE_CURRENT_SOURCE_DIR})
set(PHD_TESTS_INCLUDE ${PHD_TESTS_DIR}/include)
set(PHD_TESTS_STUBS ${PHD_TESTS_DIR}/stubs)

# Common interface for every test target: gtest + std headers.
add_library(phd_test_common INTERFACE)
target_link_libraries(phd_test_common INTERFACE GTest::gtest GTest::gtest_main)
target_compile_features(phd_test_common INTERFACE cxx_std_20)

# C/C++ standard says #include "phd.h" finds the source file's own
# directory first - so for json_parser.cpp in src/, the real src/phd.h
# always wins over our shadow no matter what -iquote does. Force-include
# the shadow first so PHD_H_INCLUDED is already set when the production
# source's #include "phd.h" line runs, making it a no-op.
#
# Force-include flag is compiler-specific: GCC/Clang use `-include FILE`,
# MSVC uses `/FI FILE`. MSVC silently ignores `-include` with warning
# D9002, so passing the wrong flag produces a confusing missing-header
# error rather than a clear failure.
if(MSVC)
  target_compile_options(phd_test_common INTERFACE /FI${PHD_TESTS_INCLUDE}/phd.h)
else()
  target_compile_options(phd_test_common INTERFACE -include ${PHD_TESTS_INCLUDE}/phd.h)
endif()
target_include_directories(phd_test_common INTERFACE
  ${PHD_TESTS_INCLUDE}
  ${phd_src_dir}
)

############################################################################
# test_json_parser  --  json_parser.cpp is std-only, so it just needs the
# minimal phd.h substitute.
############################################################################
add_executable(test_json_parser
  ${PHD_TESTS_DIR}/json/test_json_parser.cpp
  ${phd_src_dir}/json_parser.cpp
)
target_link_libraries(test_json_parser PRIVATE phd_test_common)
set_property(TARGET test_json_parser PROPERTY FOLDER "Unit tests")
add_test(NAME test_json_parser COMMAND test_json_parser)

############################################################################
# test_jsonrpc_schema  --  pins the canonical event-server JSON-RPC
# message shapes from the consumer's POV. event_server.cpp has too much
# Mount/Camera coupling to call its formatters directly; this fixture-
# based contract test keeps documented field names from silently rotting.
############################################################################
add_executable(test_jsonrpc_schema
  ${PHD_TESTS_DIR}/event_server/test_jsonrpc_schema.cpp
  ${phd_src_dir}/json_parser.cpp
)
target_link_libraries(test_jsonrpc_schema PRIVATE phd_test_common)
set_property(TARGET test_jsonrpc_schema PROPERTY FOLDER "Unit tests")
add_test(NAME test_jsonrpc_schema COMMAND test_jsonrpc_schema)

############################################################################
# test_alpaca_schema  --  pins the Alpaca request/response shapes the
# alpaca_client / alpaca_discovery modules read and write. Same pattern as
# test_jsonrpc_schema: full round-trip would need wxApp + curl + a mock
# server; here we contract-test the documented JSON shapes via JsonParser.
############################################################################
add_executable(test_alpaca_schema
  ${PHD_TESTS_DIR}/alpaca/test_alpaca_schema.cpp
  ${phd_src_dir}/json_parser.cpp
)
target_link_libraries(test_alpaca_schema PRIVATE phd_test_common)
set_property(TARGET test_alpaca_schema PROPERTY FOLDER "Unit tests")
add_test(NAME test_alpaca_schema COMMAND test_alpaca_schema)

############################################################################
# test_alpaca_request_limits  --  alpaca_request_limits.cpp (#294): one
# request's own timeout and abort check, on a real curl handle against a
# local socket that accepts and never answers (the e2e fake's stall), and
# the handle's state after it.
############################################################################
find_package(Threads REQUIRED)
add_executable(test_alpaca_request_limits
  ${PHD_TESTS_DIR}/alpaca/test_alpaca_request_limits.cpp
  ${phd_src_dir}/alpaca_request_limits.cpp
)
target_link_libraries(test_alpaca_request_limits PRIVATE phd_test_common ${CURL_LIBRARIES} Threads::Threads)
set_property(TARGET test_alpaca_request_limits PROPERTY FOLDER "Unit tests")
add_test(NAME test_alpaca_request_limits COMMAND test_alpaca_request_limits)

############################################################################
# test_discovery_logic  --  models the host:port parse and dedupe-set
# semantics shared by AlpacaDiscovery and INDIDiscovery, without needing
# real sockets.
############################################################################
add_executable(test_discovery_logic
  ${PHD_TESTS_DIR}/discovery/test_discovery_logic.cpp
)
target_link_libraries(test_discovery_logic PRIVATE phd_test_common)
set_property(TARGET test_discovery_logic PROPERTY FOLDER "Unit tests")
add_test(NAME test_discovery_logic COMMAND test_discovery_logic)

############################################################################
# test_guide_algorithm_math  --  links the REAL guide_algorithm_kernels.cpp:
# the Hysteresis and ResistSwitch math on fixed scenarios, the ResistSwitch
# overshoot veto pinned explicitly (#142). Identity's one-line result() is
# still mirrored in the test.
############################################################################
add_executable(test_guide_algorithm_math
  ${PHD_TESTS_DIR}/algorithms/test_guide_algorithm_math.cpp
  ${phd_src_dir}/guide_algorithm_kernels.cpp
)
target_link_libraries(test_guide_algorithm_math PRIVATE phd_test_common)
set_property(TARGET test_guide_algorithm_math PROPERTY FOLDER "Unit tests")
add_test(NAME test_guide_algorithm_math COMMAND test_guide_algorithm_math)

############################################################################
# test_guide_algorithm_kernels  --  links the REAL guide_algorithm_kernels.cpp,
# the per-frame math of the Hysteresis and ResistSwitch guide algorithms
# (#142), the RA and Dec defaults. Every characterization test is a typed
# test that runs on a frozen copy of the production result(), reset() and
# setters before the extraction (tests/algorithms/legacy, compiled against
# mechanical wx stand-ins; check_twin.sh diffs it against the source) and on
# production as it now is over the kernel (extracted_algorithms.cpp); a
# differential test drives both with seeded call sequences and requires
# identical results, state and Debug lines, doubles bit for bit.
############################################################################
add_executable(test_guide_algorithm_kernels
  ${PHD_TESTS_DIR}/algorithms/test_algorithm_characterization.cpp
  ${PHD_TESTS_DIR}/algorithms/test_algorithm_parity.cpp
  ${PHD_TESTS_DIR}/algorithms/extracted_algorithms.cpp
  ${PHD_TESTS_DIR}/algorithms/legacy/algorithm_twin.cpp
  ${PHD_TESTS_DIR}/algorithms/legacy/hysteresis_legacy.cpp
  ${PHD_TESTS_DIR}/algorithms/legacy/resistswitch_legacy.cpp
  ${phd_src_dir}/guide_algorithm_kernels.cpp
)
target_link_libraries(test_guide_algorithm_kernels PRIVATE phd_test_common)
# GCC in GNU mode (gnu++20) and Clang contract a * b + c * d into an FMA, and which product
# they fuse depends on the code around it: the frozen twin's copy of the Hysteresis blend is
# fused on the other product than production's result() was, so the two would differ by an
# ulp for reasons that are not in the source. With contraction off, both sides compute the
# source arithmetic exactly and the differential compares that, bit for bit.
if(NOT MSVC)
  target_compile_options(test_guide_algorithm_kernels PRIVATE -ffp-contract=off)
endif()
set_property(TARGET test_guide_algorithm_kernels PROPERTY FOLDER "Unit tests")
add_test(NAME test_guide_algorithm_kernels COMMAND test_guide_algorithm_kernels)

############################################################################
# test_guiding_stats  --  links the REAL production guiding_stats.cpp, which
# has zero wx/Mount coupling. Exercises DescriptiveStats, the HPF/LPF
# filters, AxisStats (incl. linear fit) and WindowedAxisStats windowing.
############################################################################
add_executable(test_guiding_stats
  ${PHD_TESTS_DIR}/guiding_stats/test_guiding_stats.cpp
  ${phd_src_dir}/guiding_stats.cpp
)
target_link_libraries(test_guiding_stats PRIVATE phd_test_common)
set_property(TARGET test_guiding_stats PROPERTY FOLDER "Unit tests")
add_test(NAME test_guiding_stats COMMAND test_guiding_stats)

############################################################################
# test_guide_history  --  links the REAL production guide_history.cpp (the
# guide-step history and summary stats behind get_guide_history, moved out
# of the History graph window in #115 step 2) against the REAL
# guiding_stats.cpp. No wx coupling.
############################################################################
add_executable(test_guide_history
  ${PHD_TESTS_DIR}/guide_history/test_guide_history.cpp
  ${phd_src_dir}/guide_history.cpp
  ${phd_src_dir}/guiding_stats.cpp
)
target_link_libraries(test_guide_history PRIVATE phd_test_common)
set_property(TARGET test_guide_history PROPERTY FOLDER "Unit tests")
add_test(NAME test_guide_history COMMAND test_guide_history)

############################################################################
# test_zfilter  --  links the REAL production zfilterfactory.cpp (pure DSP
# math, no wx coupling). Verifies filter-design invariants plus an
# end-to-end recurrence proving unity-DC-gain low-pass behaviour.
############################################################################
add_executable(test_zfilter
  ${PHD_TESTS_DIR}/zfilter/test_zfilter.cpp
  ${phd_src_dir}/zfilterfactory.cpp
)
target_link_libraries(test_zfilter PRIVATE phd_test_common)
set_property(TARGET test_zfilter PROPERTY FOLDER "Unit tests")
add_test(NAME test_zfilter COMMAND test_zfilter)

############################################################################
# test_guide_algorithm_lowpass  --  links the REAL Lowpass/Lowpass2 decision
# math (guide_algorithm_lowpass_math.cpp) against the REAL WindowedAxisStats
# (guiding_stats.cpp). The algorithm .cpp files themselves carry wx GUI
# ConfigDialogPanes, so the math was factored into a wx-free helper the
# production result()/reset() now delegate to.
############################################################################
add_executable(test_guide_algorithm_lowpass
  ${PHD_TESTS_DIR}/algorithms/test_guide_algorithm_lowpass.cpp
  ${phd_src_dir}/guide_algorithm_lowpass_math.cpp
  ${phd_src_dir}/guiding_stats.cpp
)
target_link_libraries(test_guide_algorithm_lowpass PRIVATE phd_test_common)
set_property(TARGET test_guide_algorithm_lowpass PROPERTY FOLDER "Unit tests")
add_test(NAME test_guide_algorithm_lowpass COMMAND test_guide_algorithm_lowpass)

############################################################################
# test_calibration_transform  --  links the REAL production
# calibration_transform.cpp, the camera<->mount coordinate transforms
# extracted from Mount. No wx coupling. Verifies the rotation via
# round-trip, length-preservation, known-rotation and sign-flip invariants.
# test_dec_compensation.cpp: what entering Guiding does with the RA rate for
# the Dec now, compensate, alert or nothing (#157).
############################################################################
add_executable(test_calibration_transform
  ${PHD_TESTS_DIR}/calibration/test_calibration_transform.cpp
  ${PHD_TESTS_DIR}/calibration/test_dec_compensation.cpp
  ${phd_src_dir}/calibration_transform.cpp
)
target_link_libraries(test_calibration_transform PRIVATE phd_test_common)
set_property(TARGET test_calibration_transform PROPERTY FOLDER "Unit tests")
add_test(NAME test_calibration_transform COMMAND test_calibration_transform)

############################################################################
# test_calibration_adapt  --  links the REAL production calibration_codec.cpp
# (the calibration's profile keys, defaults and step-list text, from
# Mount::SetCalibration / GetLastCalibration / Save- and
# LoadCalibrationDetails), calibration_adjust.cpp (what entering Guiding does
# to the calibration: Dec compensation, the meridian flip, the rotator and
# the binning rescale, from Mount::AdjustCalibrationForScopePointing and
# FlipCalibration), rotator_angle.cpp (which rotator angle is read, #346, over
# alpaca_errors.cpp) and calibration_sanity.cpp (Scope::SanityCheckCalibration's
# advisory checks) (#142). std-only.
############################################################################
add_executable(test_calibration_adapt
  ${PHD_TESTS_DIR}/calibration/test_calibration_codec.cpp
  ${PHD_TESTS_DIR}/calibration/test_calibration_adjust.cpp
  ${PHD_TESTS_DIR}/calibration/test_calibration_sanity.cpp
  ${PHD_TESTS_DIR}/calibration/test_rotator_angle.cpp
  ${phd_src_dir}/calibration_codec.cpp
  ${phd_src_dir}/calibration_adjust.cpp
  ${phd_src_dir}/calibration_sanity.cpp
  ${phd_src_dir}/calibration_transform.cpp
  ${phd_src_dir}/alpaca_errors.cpp
  ${phd_src_dir}/rotator_angle.cpp
)
target_link_libraries(test_calibration_adapt PRIVATE phd_test_common)
set_property(TARGET test_calibration_adapt PROPERTY FOLDER "Unit tests")
add_test(NAME test_calibration_adapt COMMAND test_calibration_adapt)

############################################################################
# test_guiding_assistant_math  --  links the REAL production
# guiding_assistant_math.cpp (the Guiding Assistant's sample statistics,
# polar-alignment estimate and recommendation logic, extracted from
# GuidingAsstWin) against the REAL guiding_stats.cpp. No wx coupling; the
# dialog and the headless guiding_assistant_* RPC controller both delegate
# to it.
############################################################################
add_executable(test_guiding_assistant_math
  ${PHD_TESTS_DIR}/guiding_assistant/test_guiding_assistant_math.cpp
  ${phd_src_dir}/guiding_assistant_math.cpp
  ${phd_src_dir}/guiding_stats.cpp
)
target_link_libraries(test_guiding_assistant_math PRIVATE phd_test_common)
set_property(TARGET test_guiding_assistant_math PROPERTY FOLDER "Unit tests")
add_test(NAME test_guiding_assistant_math COMMAND test_guiding_assistant_math)

############################################################################
# test_star_find  --  links the REAL production star_find_core.cpp (the star
# detection pixel math extracted from Star::Find) and feeds it a real FITS
# fixture loaded directly with cfitsio. Unlike the other suites this needs
# cfitsio (not wx); the production star.cpp/usImage.cpp are too app-coupled to
# link, which is exactly why the math was extracted.
############################################################################
find_library(CFITSIO_LIB NAMES cfitsio)
find_path(CFITSIO_INC NAMES fitsio.h)
if(CFITSIO_LIB AND CFITSIO_INC)
  add_executable(test_star_find
    ${PHD_TESTS_DIR}/star/test_star_find.cpp
    ${phd_src_dir}/star_find_core.cpp
  )
  target_link_libraries(test_star_find PRIVATE phd_test_common ${CFITSIO_LIB})
  target_include_directories(test_star_find PRIVATE ${CFITSIO_INC})
  target_compile_definitions(test_star_find PRIVATE PHD_FIXTURE_DIR="${PHD_PROJECT_ROOT_DIR}")
  set_property(TARGET test_star_find PROPERTY FOLDER "Unit tests")
  add_test(NAME test_star_find COMMAND test_star_find)
else()
  message(STATUS "cfitsio not found - skipping test_star_find")
endif()

############################################################################
# test_star_find_synthetic  --  the same REAL star_find_core.cpp on synthetic
# frames (#142): pixel-integrated Gaussian stars with seeded noise
# (star/synthetic_star.h). Centroid accuracy and precision, HFD, SNR,
# saturation and the rejection branches. std-only, no cfitsio.
############################################################################
add_executable(test_star_find_synthetic
  ${PHD_TESTS_DIR}/star/test_star_find_synthetic.cpp
  ${phd_src_dir}/star_find_core.cpp
)
target_link_libraries(test_star_find_synthetic PRIVATE phd_test_common)
set_property(TARGET test_star_find_synthetic PROPERTY FOLDER "Unit tests")
add_test(NAME test_star_find_synthetic COMMAND test_star_find_synthetic)

############################################################################
# test_jpeg_encode  --  the REAL image_stretch.cpp and jpeg_encode.cpp, the
# wx-free stretch and libjpeg encoder of GET /api/frame.jpg (#115, slice
# S7.1): the stretch against a frozen twin of usImage::CopyToImage
# (image/legacy/copy_to_image_legacy.h) byte for byte, and the JPEG decoded
# back with libjpeg. Needs libjpeg, which phd2 links too.
############################################################################
find_package(JPEG REQUIRED)
add_executable(test_jpeg_encode
  ${PHD_TESTS_DIR}/image/test_jpeg_encode.cpp
  ${phd_src_dir}/image_stretch.cpp
  ${phd_src_dir}/jpeg_encode.cpp
)
target_link_libraries(test_jpeg_encode PRIVATE phd_test_common JPEG::JPEG)
set_property(TARGET test_jpeg_encode PROPERTY FOLDER "Unit tests")
add_test(NAME test_jpeg_encode COMMAND test_jpeg_encode)

############################################################################
# test_rect_math  --  rect_math.h's RectIntersect and RectContains, which
# stand in for wxRect's out-of-line Intersect and Contains (wx core) in the
# model code (#115, slice S8.1). Header only; std-only.
############################################################################
add_executable(test_rect_math
  ${PHD_TESTS_DIR}/image/test_rect_math.cpp
)
target_link_libraries(test_rect_math PRIVATE phd_test_common)
set_property(TARGET test_rect_math PROPERTY FOLDER "Unit tests")
add_test(NAME test_rect_math COMMAND test_rect_math)

############################################################################
# test_bin_pixels  --  bin_pixels.h's software binning against a direct
# calculation, at sizes that do and do not divide evenly (#356). Header only.
############################################################################
add_executable(test_bin_pixels
  ${PHD_TESTS_DIR}/image/test_bin_pixels.cpp
)
target_link_libraries(test_bin_pixels PRIVATE phd_test_common)
set_property(TARGET test_bin_pixels PROPERTY FOLDER "Unit tests")
add_test(NAME test_bin_pixels COMMAND test_bin_pixels)

############################################################################
# test_bad_pixels  --  bad_pixels.cpp: the hot and cold pixels a defect map is
# chosen from, many with the same value (#351). std-only.
############################################################################
add_executable(test_bad_pixels
  ${PHD_TESTS_DIR}/image/test_bad_pixels.cpp
  ${phd_src_dir}/bad_pixels.cpp
)
target_link_libraries(test_bad_pixels PRIVATE phd_test_common)
set_property(TARGET test_bad_pixels PROPERTY FOLDER "Unit tests")
add_test(NAME test_bad_pixels COMMAND test_bad_pixels)

############################################################################
# test_imaging_gear  --  imaging_gear.cpp / imaging_gear_poller.cpp: the
# imaging-train guide log lines (design/IMAGING_GEAR_LOG.md), pixel scale,
# unknown values, Alpaca device selection, and the background poller
# (driven by a fake read-only Reader). std-only.
############################################################################
add_executable(test_imaging_gear
  ${PHD_TESTS_DIR}/imaging_gear/test_imaging_gear.cpp
  ${PHD_TESTS_DIR}/imaging_gear/test_imaging_gear_poller.cpp
  ${phd_src_dir}/imaging_gear.cpp
  ${phd_src_dir}/imaging_gear_poller.cpp
)
find_package(Threads REQUIRED)
target_link_libraries(test_imaging_gear PRIVATE phd_test_common Threads::Threads)
set_property(TARGET test_imaging_gear PROPERTY FOLDER "Unit tests")
add_test(NAME test_imaging_gear COMMAND test_imaging_gear)

############################################################################
# test_jsonrpc_request  --  jsonrpc_request.cpp: the checks an event-server
# JSON-RPC request gets before dispatch, and the id its error echoes (#118).
# std-only.
############################################################################
add_executable(test_jsonrpc_request
  ${PHD_TESTS_DIR}/event_server/test_jsonrpc_request.cpp
  ${phd_src_dir}/jsonrpc_request.cpp
  ${phd_src_dir}/json_parser.cpp
)
target_link_libraries(test_jsonrpc_request PRIVATE phd_test_common)
set_property(TARGET test_jsonrpc_request PROPERTY FOLDER "Unit tests")
add_test(NAME test_jsonrpc_request COMMAND test_jsonrpc_request)

############################################################################
# test_variable_delay  --  variable_delay.cpp: the seconds <-> ms conversion
# of get_ and set_variable_delay_settings (#174). std-only.
############################################################################
add_executable(test_variable_delay
  ${PHD_TESTS_DIR}/event_server/test_variable_delay.cpp
  ${phd_src_dir}/variable_delay.cpp
)
target_link_libraries(test_variable_delay PRIVATE phd_test_common)
set_property(TARGET test_variable_delay PROPERTY FOLDER "Unit tests")
add_test(NAME test_variable_delay COMMAND test_variable_delay)

############################################################################
# test_profile_defaults  --  reads src/*.cpp: every read of a profile key
# passes the same default (#191). std-only, links no production code.
############################################################################
add_executable(test_profile_defaults
  ${PHD_TESTS_DIR}/event_server/test_profile_defaults.cpp
)
target_compile_definitions(test_profile_defaults PRIVATE PHD_SRC_DIR="${phd_src_dir}")
target_link_libraries(test_profile_defaults PRIVATE phd_test_common)
set_property(TARGET test_profile_defaults PROPERTY FOLDER "Unit tests")
add_test(NAME test_profile_defaults COMMAND test_profile_defaults)

############################################################################
# test_alpaca_gain  --  alpaca_gain.cpp: the GainMin/GainMax support
# decision and the 0-100 % -> raw gain mapping CameraAlpaca uses. std-only.
############################################################################
add_executable(test_alpaca_gain
  ${PHD_TESTS_DIR}/camera/test_alpaca_gain.cpp
  ${phd_src_dir}/alpaca_gain.cpp
)
target_link_libraries(test_alpaca_gain PRIVATE phd_test_common)
set_property(TARGET test_alpaca_gain PROPERTY FOLDER "Unit tests")
add_test(NAME test_alpaca_gain COMMAND test_alpaca_gain)

############################################################################
# test_alpaca_poll  --  alpaca_poll.cpp: the ImageReady poll interval
# CameraAlpaca waits between polls during the readout (#120). std-only.
############################################################################
add_executable(test_alpaca_poll
  ${PHD_TESTS_DIR}/camera/test_alpaca_poll.cpp
  ${phd_src_dir}/alpaca_poll.cpp
)
target_link_libraries(test_alpaca_poll PRIVATE phd_test_common)
set_property(TARGET test_alpaca_poll PROPERTY FOLDER "Unit tests")
add_test(NAME test_alpaca_poll COMMAND test_alpaca_poll)

############################################################################
# test_alpaca_frame  --  alpaca_frame.cpp: where the pixels of a picture an
# Alpaca camera sent go in the frame (#347), and the [x][y] order of a JSON
# ImageArray (#356), read with json_parser.cpp. std-only.
############################################################################
add_executable(test_alpaca_frame
  ${PHD_TESTS_DIR}/camera/test_alpaca_frame.cpp
  ${phd_src_dir}/alpaca_frame.cpp
  ${phd_src_dir}/json_parser.cpp
)
target_link_libraries(test_alpaca_frame PRIVATE phd_test_common)
set_property(TARGET test_alpaca_frame PROPERTY FOLDER "Unit tests")
add_test(NAME test_alpaca_frame COMMAND test_alpaca_frame)

############################################################################
# test_exposure_abort  --  exposure_abort.cpp: how a running exposure ends
# on a stop, a shutdown and cancel_dark_build (openastro-ara#2321). std-only.
############################################################################
add_executable(test_exposure_abort
  ${PHD_TESTS_DIR}/camera/test_exposure_abort.cpp
  ${phd_src_dir}/exposure_abort.cpp
)
target_link_libraries(test_exposure_abort PRIVATE phd_test_common)
set_property(TARGET test_exposure_abort PROPERTY FOLDER "Unit tests")
add_test(NAME test_exposure_abort COMMAND test_exposure_abort)

############################################################################
# test_alpaca_errors  --  alpaca_errors.cpp: which Alpaca capture errors
# disconnect the camera with reconnect (1031 at once, 1280 three in a row)
# and reading an Alpaca error out of a JSON response (#103). std-only.
############################################################################
add_executable(test_alpaca_errors
  ${PHD_TESTS_DIR}/camera/test_alpaca_errors.cpp
  ${phd_src_dir}/alpaca_errors.cpp
  ${phd_src_dir}/json_parser.cpp
)
target_link_libraries(test_alpaca_errors PRIVATE phd_test_common)
set_property(TARGET test_alpaca_errors PROPERTY FOLDER "Unit tests")
add_test(NAME test_alpaca_errors COMMAND test_alpaca_errors)

############################################################################
# test_connect_request  --  connect_request.cpp: device names and the
# refuse-while-busy rules for per-device set_connected (#84), and the
# per-request camera-change latch (#139). std-only.
############################################################################
add_executable(test_connect_request
  ${PHD_TESTS_DIR}/equipment/test_connect_request.cpp
  ${phd_src_dir}/connect_request.cpp
)
target_link_libraries(test_connect_request PRIVATE phd_test_common)
set_property(TARGET test_connect_request PROPERTY FOLDER "Unit tests")
add_test(NAME test_connect_request COMMAND test_connect_request)

############################################################################
# test_gear_selection  --  gear_selection.cpp: which camera, mount and
# rotator a profile's saved choices select (#115 step 3): the list match
# without case, the INDI rule, the stale-choice fallbacks, the camera's
# saved-name chain, the camera-change test and the camera-id key. std-only.
############################################################################
add_executable(test_gear_selection
  ${PHD_TESTS_DIR}/equipment/test_gear_selection.cpp
  ${phd_src_dir}/gear_selection.cpp
)
target_link_libraries(test_gear_selection PRIVATE phd_test_common)
set_property(TARGET test_gear_selection PROPERTY FOLDER "Unit tests")
add_test(NAME test_gear_selection COMMAND test_gear_selection)

############################################################################
# test_gear_session  --  gear_session.cpp: the sequencing of a gear request
# (#115 step 3) over a recording fake GearPort: the leaf order of connect
# all and disconnect all, every error text, no-ops and refusals, the
# request depth and latch session (#139), and the end of request, run once
# per accepted request. std-only.
############################################################################
add_executable(test_gear_session
  ${PHD_TESTS_DIR}/equipment/test_gear_session.cpp
  ${phd_src_dir}/gear_session.cpp
  ${phd_src_dir}/connect_request.cpp
)
target_link_libraries(test_gear_session PRIVATE phd_test_common)
set_property(TARGET test_gear_session PROPERTY FOLDER "Unit tests")
add_test(NAME test_gear_session COMMAND test_gear_session)

############################################################################
# test_connect_retry  --  connect_retry.cpp: the background retry of a
# selected device that failed to connect, its gates, the Alpaca probe run
# before a connect, and the guide refusal text (#104). std-only.
############################################################################
add_executable(test_connect_retry
  ${PHD_TESTS_DIR}/equipment/test_connect_retry.cpp
  ${phd_src_dir}/connect_retry.cpp
  ${phd_src_dir}/connect_request.cpp
  ${phd_src_dir}/alpaca_errors.cpp
  ${phd_src_dir}/json_parser.cpp
)
target_link_libraries(test_connect_retry PRIVATE phd_test_common Threads::Threads)
set_property(TARGET test_connect_retry PROPERTY FOLDER "Unit tests")
add_test(NAME test_connect_retry COMMAND test_connect_retry)

############################################################################
# test_pulse_wait  --  pulse_wait.cpp: how long ScopeAlpaca::Guide waits
# for an Alpaca PulseGuide, timed from the request (#119), and the PulseGuide
# request's own timeout (#294). std-only.
############################################################################
add_executable(test_pulse_wait
  ${PHD_TESTS_DIR}/equipment/test_pulse_wait.cpp
  ${phd_src_dir}/pulse_wait.cpp
)
target_link_libraries(test_pulse_wait PRIVATE phd_test_common)
set_property(TARGET test_pulse_wait PROPERTY FOLDER "Unit tests")
add_test(NAME test_pulse_wait COMMAND test_pulse_wait)

############################################################################
# test_log_limits  --  log_limits.cpp: when the debug log starts a new file
# (size cap, clock set forward) and which old logs go when the log folder is
# over its size cap (#326). std-only.
############################################################################
add_executable(test_log_limits
  ${PHD_TESTS_DIR}/logging/test_log_limits.cpp
  ${phd_src_dir}/log_limits.cpp
)
target_link_libraries(test_log_limits PRIVATE phd_test_common)
set_property(TARGET test_log_limits PROPERTY FOLDER "Unit tests")
add_test(NAME test_log_limits COMMAND test_log_limits)

############################################################################
# test_guide_rate_probe  --  guide_rate_probe.cpp: whether ScopeAlpaca reads
# the mount's guide rates again after a failed read. std-only.
############################################################################
add_executable(test_guide_rate_probe
  ${PHD_TESTS_DIR}/equipment/test_guide_rate_probe.cpp
  ${phd_src_dir}/alpaca_errors.cpp
  ${phd_src_dir}/guide_rate_probe.cpp
)
target_link_libraries(test_guide_rate_probe PRIVATE phd_test_common)
set_property(TARGET test_guide_rate_probe PROPERTY FOLDER "Unit tests")
add_test(NAME test_guide_rate_probe COMMAND test_guide_rate_probe)

############################################################################
# test_capture_cleanup  --  capture_cleanup.cpp: pruning of the
# save_image_XXXXXX frames the daemon names itself (#93). std-only.
############################################################################
add_executable(test_capture_cleanup
  ${PHD_TESTS_DIR}/capture/test_capture_cleanup.cpp
  ${phd_src_dir}/capture_cleanup.cpp
)
target_link_libraries(test_capture_cleanup PRIVATE phd_test_common)
set_property(TARGET test_capture_cleanup PROPERTY FOLDER "Unit tests")
add_test(NAME test_capture_cleanup COMMAND test_capture_cleanup)

############################################################################
# test_camera_reconnect  --  camera_reconnect.h: whether a camera reconnect
# made during a capture ends in EquipmentReconnected or
# EquipmentReconnectFailed, by the frames after it (#243, #340). std-only.
############################################################################
add_executable(test_camera_reconnect
  ${PHD_TESTS_DIR}/capture/test_camera_reconnect.cpp
)
target_link_libraries(test_camera_reconnect PRIVATE phd_test_common)
set_property(TARGET test_camera_reconnect PROPERTY FOLDER "Unit tests")
add_test(NAME test_camera_reconnect COMMAND test_camera_reconnect)

############################################################################
# test_capture_failure  --  capture_failure.cpp: the reason a failed capture
# reports to clients (SingleFrameComplete / SettleDone / dark-build error /
# Alert), built from the failed Alpaca call or the driver's alert (#97), and
# whether a failed calibration frame is exposed again (#116) or a failed
# guiding frame is dropped (#136), and the phase of each guider state.
# std-only.
############################################################################
add_executable(test_capture_failure
  ${PHD_TESTS_DIR}/capture/test_capture_failure.cpp
  ${phd_src_dir}/capture_failure.cpp
  ${phd_src_dir}/alpaca_errors.cpp
  ${phd_src_dir}/json_parser.cpp
)
target_link_libraries(test_capture_failure PRIVATE phd_test_common)
set_property(TARGET test_capture_failure PROPERTY FOLDER "Unit tests")
add_test(NAME test_capture_failure COMMAND test_capture_failure)

############################################################################
# test_exposure_choice  --  exposure_choice.cpp: the guide exposure choice
# (the durations, the custom one last, and the entry set_exposure selects
# for a value and what each entry means), before #115 slice S6.2 drops the
# combo box behind it (#115, slice N5). std-only.
############################################################################
add_executable(test_exposure_choice
  ${PHD_TESTS_DIR}/capture/test_exposure_choice.cpp
  ${phd_src_dir}/exposure_choice.cpp
)
target_link_libraries(test_exposure_choice PRIVATE phd_test_common)
set_property(TARGET test_exposure_choice PROPERTY FOLDER "Unit tests")
add_test(NAME test_exposure_choice COMMAND test_exposure_choice)

############################################################################
# test_settle_frame  --  settle_frame.cpp: what one guide frame does to a
# guide or dither settle, including a frame dropped after a transient
# capture failure (#136). std-only.
############################################################################
add_executable(test_settle_frame
  ${PHD_TESTS_DIR}/guiding/test_settle_frame.cpp
  ${phd_src_dir}/settle_frame.cpp
)
target_link_libraries(test_settle_frame PRIVATE phd_test_common)
set_property(TARGET test_settle_frame PROPERTY FOLDER "Unit tests")
add_test(NAME test_settle_frame COMMAND test_settle_frame)

############################################################################
# test_settle_tracker  --  settle_tracker.cpp: PhdController's settle timers
# (the timeout from the settle's start, the in-range run from its first
# frame) and frame counts, on an injected clock, with steps of the system
# time of +-1 h, and the clock PhdController gives it, the steady one (#142,
# #257). std-only.
############################################################################
add_executable(test_settle_tracker
  ${PHD_TESTS_DIR}/guiding/test_settle_tracker.cpp
  ${phd_src_dir}/settle_tracker.cpp
  ${phd_src_dir}/settle_frame.cpp
  ${phd_src_dir}/monotonic_timers.cpp
)
target_link_libraries(test_settle_tracker PRIVATE phd_test_common)
set_property(TARGET test_settle_tracker PROPERTY FOLDER "Unit tests")
add_test(NAME test_settle_tracker COMMAND test_settle_tracker)

############################################################################
# test_phd_controller  --  the REAL phdcontrol.cpp (PhdController's guide and
# dither state machine) driven frame by frame through a recording fake of
# its ControllerHost (controller_host.h): one SettleDone on every way out,
# the Dec guide mode plan of a dither, the #255 calibration on entering
# guiding and STATE_WAIT_SELECTED (#142, slice T2f). phdcontrol_shim.h gives
# it wxString, wxRect and the Debug log. std-only.
############################################################################
add_executable(test_phd_controller
  ${PHD_TESTS_DIR}/guiding/test_phd_controller.cpp
  ${phd_src_dir}/phdcontrol.cpp
  ${phd_src_dir}/settle_tracker.cpp
  ${phd_src_dir}/settle_frame.cpp
  ${phd_src_dir}/monotonic_timers.cpp
)
if(MSVC)
  target_compile_options(test_phd_controller PRIVATE /FI${PHD_TESTS_DIR}/guiding/phdcontrol_shim.h)
else()
  # SHELL: keeps this -include from being merged with phd_test_common's (CMake de-duplicates options)
  target_compile_options(test_phd_controller PRIVATE "SHELL:-include ${PHD_TESTS_DIR}/guiding/phdcontrol_shim.h")
endif()
target_link_libraries(test_phd_controller PRIVATE phd_test_common)
set_property(TARGET test_phd_controller PROPERTY FOLDER "Unit tests")
add_test(NAME test_phd_controller COMMAND test_phd_controller)

############################################################################
# test_guide_distance_tracker  --  guide_distance_tracker.cpp: the guider's
# averaged distance behind CurrentError and CurrentErrorSmoothed (the short
# and long averages, the dither bump, the re-seed, the 100 px after 20 s with
# no star, RA only), on an injected clock (#142). std-only.
############################################################################
add_executable(test_guide_distance_tracker
  ${PHD_TESTS_DIR}/guiding/test_guide_distance_tracker.cpp
  ${phd_src_dir}/guide_distance_tracker.cpp
  ${phd_src_dir}/monotonic_timers.cpp
)
target_link_libraries(test_guide_distance_tracker PRIVATE phd_test_common)
set_property(TARGET test_guide_distance_tracker PROPERTY FOLDER "Unit tests")
add_test(NAME test_guide_distance_tracker COMMAND test_guide_distance_tracker)

############################################################################
# test_dither_random  --  dither_random.cpp: the offsets of a random dither,
# from a generator of its own seeded at startup so a daemon start does not
# repeat the last start's dithers, with the old distribution and range
# (#173); and their sum, which stays near the start (#358). std-only.
############################################################################
add_executable(test_dither_random
  ${PHD_TESTS_DIR}/guiding/test_dither_random.cpp
  ${phd_src_dir}/dither_random.cpp
  ${phd_src_dir}/guider_state_machine.cpp
)
target_link_libraries(test_dither_random PRIVATE phd_test_common)
set_property(TARGET test_dither_random PROPERTY FOLDER "Unit tests")
add_test(NAME test_dither_random COMMAND test_dither_random)

############################################################################
# test_restore_calibration  --  restore_calibration.cpp: when
# restore_calibration is refused, returns false or ends a stale guide
# request before restoring (#102); clear_calibration is refused while
# calibrating (#137). std-only.
############################################################################
add_executable(test_restore_calibration
  ${PHD_TESTS_DIR}/calibration/test_restore_calibration.cpp
  ${phd_src_dir}/restore_calibration.cpp
)
target_link_libraries(test_restore_calibration PRIVATE phd_test_common)
set_property(TARGET test_restore_calibration PROPERTY FOLDER "Unit tests")
add_test(NAME test_restore_calibration COMMAND test_restore_calibration)

############################################################################
# test_calstep_math  --  calstep_math.cpp: the recommended calibration
# distance and step (#142), with golden values, the guard for an unknown
# image scale or guide speed, and a differential against the frozen copy of
# the CalstepDialog lines it came from (calibration/legacy, check_twin.sh
# diffs it against the source). std-only.
############################################################################
add_executable(test_calstep_math
  ${PHD_TESTS_DIR}/calibration/test_calstep_math.cpp
  ${PHD_TESTS_DIR}/calibration/legacy/calstep_legacy.cpp
  ${phd_src_dir}/calstep_math.cpp
)
target_link_libraries(test_calstep_math PRIVATE phd_test_common)
set_property(TARGET test_calstep_math PROPERTY FOLDER "Unit tests")
add_test(NAME test_calstep_math COMMAND test_calstep_math)

############################################################################
# test_image_scale  --  image_scale.h: PercentChange, the 5% test that flags
# an image-scale change, and SiderealRateFromGuideSpeed, moved out of
# AdvancedDialog with MakeImageScaleAdjustments (#115 step 4, S4.1).
# std-only, header-only.
############################################################################
add_executable(test_image_scale
  ${PHD_TESTS_DIR}/calibration/test_image_scale.cpp
)
target_link_libraries(test_image_scale PRIVATE phd_test_common)
set_property(TARGET test_image_scale PROPERTY FOLDER "Unit tests")
add_test(NAME test_image_scale COMMAND test_image_scale)

############################################################################
# test_instance_lock  --  instance_lock.cpp: where the single-instance lock
# goes, $RUNTIME_DIRECTORY under systemd or wx's default (#135). std-only.
############################################################################
add_executable(test_instance_lock
  ${PHD_TESTS_DIR}/startup/test_instance_lock.cpp
  ${phd_src_dir}/instance_lock.cpp
)
target_link_libraries(test_instance_lock PRIVATE phd_test_common)
set_property(TARGET test_instance_lock PROPERTY FOLDER "Unit tests")
add_test(NAME test_instance_lock COMMAND test_instance_lock)

############################################################################
# test_atomic_file_write  --  atomic_file_write.cpp: the config file write
# that a kill or power cut cannot leave empty, torn or missing (#142).
# POSIX, std-only.
############################################################################
add_executable(test_atomic_file_write
  ${PHD_TESTS_DIR}/startup/test_atomic_file_write.cpp
  ${phd_src_dir}/atomic_file_write.cpp
)
target_link_libraries(test_atomic_file_write PRIVATE phd_test_common)
set_property(TARGET test_atomic_file_write PROPERTY FOLDER "Unit tests")
add_test(NAME test_atomic_file_write COMMAND test_atomic_file_write)

############################################################################
# test_guide_algorithm_gp_params  --  guide_algorithm_gp_params.cpp: the
# Gaussian Process hyperparameters set_algo_param "periodLength" writes,
# the current ones with only the period changed (#138), run through the
# real GaussianProcessGuider (contrib GPGuider target). No wx coupling.
############################################################################
add_executable(test_guide_algorithm_gp_params
  ${PHD_TESTS_DIR}/algorithms/test_guide_algorithm_gp_params.cpp
  ${phd_src_dir}/guide_algorithm_gp_params.cpp
)
target_link_libraries(test_guide_algorithm_gp_params PRIVATE phd_test_common GPGuider)
set_property(TARGET test_guide_algorithm_gp_params PROPERTY FOLDER "Unit tests")
add_test(NAME test_guide_algorithm_gp_params COMMAND test_guide_algorithm_gp_params)

############################################################################
# test_gp_long_session  --  the Predictive PEC guider (contrib GPGuider
# target) over a nine hour session and after its gear time was offset by a
# dither or a new target (#353), on a test clock. No wx coupling.
############################################################################
add_executable(test_gp_long_session
  ${PHD_TESTS_DIR}/algorithms/test_gp_long_session.cpp
)
target_link_libraries(test_gp_long_session PRIVATE phd_test_common GPGuider)
set_property(TARGET test_gp_long_session PROPERTY FOLDER "Unit tests")
add_test(NAME test_gp_long_session COMMAND test_gp_long_session)

############################################################################
# test_edge_allowance  --  edge_allowance.cpp: how far beyond the search
# region auto-select keeps a star from the frame edge, including a guide
# with recalibrate: true on a calibrated mount (#140). std-only.
############################################################################
add_executable(test_edge_allowance
  ${PHD_TESTS_DIR}/star/test_edge_allowance.cpp
  ${phd_src_dir}/edge_allowance.cpp
)
target_link_libraries(test_edge_allowance PRIVATE phd_test_common)
set_property(TARGET test_edge_allowance PROPERTY FOLDER "Unit tests")
add_test(NAME test_edge_allowance COMMAND test_edge_allowance)

############################################################################
# test_monotonic_timers  --  monotonic_timers.cpp: how long ago Guider last
# found the star (the 100 px large distance after 20 s) and MyFrame's camera
# reconnect throttle (3 attempts in 60 s), on an injected clock, and the
# clock their callers read (#226); the set_pa_session lease on an injected
# clock, and that ClockMs is the same steady clock in milliseconds (#231);
# RunTimer, the GA sampling's and the backlash measurement's timer, on an
# injected clock and on the clock it reads itself (#235).
# std-only.
############################################################################
add_executable(test_monotonic_timers
  ${PHD_TESTS_DIR}/guiding/test_monotonic_timers.cpp
  ${phd_src_dir}/monotonic_timers.cpp
)
target_link_libraries(test_monotonic_timers PRIVATE phd_test_common)
set_property(TARGET test_monotonic_timers PROPERTY FOLDER "Unit tests")
add_test(NAME test_monotonic_timers COMMAND test_monotonic_timers)

############################################################################
# test_backlash_measure  --  backlash_measure.cpp: the arithmetic of the Dec
# backlash measurement (#350), on a simulated mount with a known backlash,
# drift, position noise and uneven steps. std-only.
############################################################################
add_executable(test_backlash_measure
  ${PHD_TESTS_DIR}/guiding/test_backlash_measure.cpp
  ${phd_src_dir}/backlash_measure.cpp
)
target_link_libraries(test_backlash_measure PRIVATE phd_test_common)
set_property(TARGET test_backlash_measure PROPERTY FOLDER "Unit tests")
add_test(NAME test_backlash_measure COMMAND test_backlash_measure)

############################################################################
# no_wall_clock_timers  --  no wait or duration in src is timed with
# wxStopWatch, wxGetLocalTimeMillis or wxTimer: they follow the wall clock, and
# a step of it froze guiding, dropped the camera or stopped the connect retry
# (#369). monotonic_timers.h has RunTimer, steady_timer.h has SteadyTimer.
# Lines that are a comment may name them. A missing source folder fails.
############################################################################
add_test(NAME no_wall_clock_timers COMMAND sh -c
  "cd '${phd_src_dir}' && test -f worker_thread.cpp && ! grep -rnE '(^|[^[:alnum:]_])(wxStopWatch|wxGetLocalTimeMillis|wxTimer)([^[:alnum:]_]|$)' --include=*.cpp --include=*.h . | grep -vE '^[^:]*:[0-9]+: *(//|[*]|/[*])'")

############################################################################
# test_steady_timer  --  steady_timer.cpp: the timer behind the connect
# retry's tick, the shutdown signal's poll and the ConfigurationChange
# debounce (#369), with a queue in place of the main loop. std-only.
############################################################################
add_executable(test_steady_timer
  ${PHD_TESTS_DIR}/guiding/test_steady_timer.cpp
  ${phd_src_dir}/steady_timer.cpp
)
target_link_libraries(test_steady_timer PRIVATE phd_test_common)
set_property(TARGET test_steady_timer PROPERTY FOLDER "Unit tests")
add_test(NAME test_steady_timer COMMAND test_steady_timer)

############################################################################
# test_shift_point  --  ShiftPoint in point.h, the lock position that follows
# a comet: the rate times the time since it was set, not moved by a step of
# the wall clock (#358).
############################################################################
add_executable(test_shift_point
  ${PHD_TESTS_DIR}/guiding/test_shift_point.cpp
  ${phd_src_dir}/monotonic_timers.cpp
)
target_link_libraries(test_shift_point PRIVATE phd_test_common)
set_property(TARGET test_shift_point PROPERTY FOLDER "Unit tests")
add_test(NAME test_shift_point COMMAND test_shift_point)

############################################################################
# test_frame_reject  --  frame_reject.cpp (MassChecker and DistanceChecker,
# the frame rejection GuiderMultiStar::UpdateCurrentPosition runs) and
# multistar_refine.h (the multi-star refine step GuiderMultiStar::RefineOffset
# delegates to), on an injected clock and a scripted star finder (#142),
# against the REAL guiding_stats.cpp. test_multistar_parity.cpp compares the
# frame rejection with a frozen copy of the guider_multistar.cpp code (the
# legacy twin, compiled against mechanical wx stand-ins; legacy/check_twin.sh
# diffs it against the source) over seeded call sequences.
############################################################################
add_executable(test_frame_reject
  ${PHD_TESTS_DIR}/guiding/test_frame_reject.cpp
  ${PHD_TESTS_DIR}/guiding/test_multistar_refine.cpp
  ${PHD_TESTS_DIR}/guiding/test_multistar_parity.cpp
  ${PHD_TESTS_DIR}/guiding/legacy/multistar_legacy.cpp
  ${phd_src_dir}/frame_reject.cpp
  ${phd_src_dir}/multistar_refine.cpp
  ${phd_src_dir}/guiding_stats.cpp
  ${phd_src_dir}/star_find_core.cpp
)
target_include_directories(test_frame_reject PRIVATE ${PHD_TESTS_DIR} ${PHD_TESTS_DIR}/guiding)
target_link_libraries(test_frame_reject PRIVATE phd_test_common)
set_property(TARGET test_frame_reject PROPERTY FOLDER "Unit tests")
add_test(NAME test_frame_reject COMMAND test_frame_reject)

############################################################################
# test_closed_loop_calibration  --  closed-loop tests of the mount
# calibration state machine (#142): a SimMount (camera angle, Dec mirror,
# cos(Dec) RA rate, Dec backlash, non-orthogonal axes, seeded noise) drives
# it frame by frame. Links the REAL production calibration_run.cpp (the
# state machine Scope delegates to) and runs every behaviour test on it and
# on a frozen copy of the scope.cpp code it replaced (the legacy twin,
# compiled against mechanical wx stand-ins); a differential test compares
# the two effect by effect over a scenario matrix and 5000 seeded scenarios.
# test_high_dec_calibration.cpp: the RA step sized for the Dec (#141).
# test_calibration_fit.cpp and test_calibration_drift.cpp: star drift, lost
# frames, refused pulses, lost replies and RA backlash (#349).
############################################################################
add_executable(test_closed_loop_calibration
  ${PHD_TESTS_DIR}/closed_loop/test_closed_loop_calibration.cpp
  ${PHD_TESTS_DIR}/closed_loop/test_calibration_run_parity.cpp
  ${PHD_TESTS_DIR}/closed_loop/test_high_dec_calibration.cpp
  ${PHD_TESTS_DIR}/closed_loop/test_calibration_fit.cpp
  ${PHD_TESTS_DIR}/closed_loop/test_calibration_drift.cpp
  ${PHD_TESTS_DIR}/closed_loop/sim_mount.cpp
  ${PHD_TESTS_DIR}/closed_loop/extracted_run.cpp
  ${PHD_TESTS_DIR}/closed_loop/legacy/legacy_twin.cpp
  ${PHD_TESTS_DIR}/closed_loop/legacy/scope_calibration_legacy.cpp
  ${phd_src_dir}/alpaca_errors.cpp
  ${phd_src_dir}/calibration_fit.cpp
  ${phd_src_dir}/calibration_run.cpp
  ${phd_src_dir}/calibration_sanity.cpp
  ${phd_src_dir}/calibration_transform.cpp
  ${phd_src_dir}/json_parser.cpp
)
target_link_libraries(test_closed_loop_calibration PRIVATE phd_test_common)
set_property(TARGET test_closed_loop_calibration PROPERTY FOLDER "Unit tests")
add_test(NAME test_closed_loop_calibration COMMAND test_closed_loop_calibration)

############################################################################
# test_guide_move_plan  --  guide_move_plan.cpp: the pulse per axis
# Mount::MoveOffset plans for a guide correction and what Scope::MoveAxis
# does to it (guiding disabled, Dec guide mode, max-duration clamp,
# limit-reached count), plus the guide sign in a closed loop through the
# real calibration_transform.cpp across camera angle, Dec mirror and a
# meridian flip (#142). std-only.
############################################################################
add_executable(test_guide_move_plan
  ${PHD_TESTS_DIR}/guiding/test_guide_move_plan.cpp
  ${PHD_TESTS_DIR}/guiding/test_guide_sign_closed_loop.cpp
  ${phd_src_dir}/guide_move_plan.cpp
  ${phd_src_dir}/calibration_transform.cpp
)
target_link_libraries(test_guide_move_plan PRIVATE phd_test_common)
set_property(TARGET test_guide_move_plan PROPERTY FOLDER "Unit tests")
add_test(NAME test_guide_move_plan COMMAND test_guide_move_plan)

############################################################################
# test_guider_state_machine  --  guider_state_machine.cpp, the guider's state
# machine out of Guider::SetState, StopGuiding, UpdateGuideState and
# MoveLockPosition (#142, slice T2c): STOP per state, the one-state-ahead
# rule, star lost and paused per state, the calibration's way to guiding,
# the #255 return to calibrating, a recalibration never skipping
# CALIBRATING_PRIMARY, and the dither's edge reflection and fast recenter.
# test_guider_state_machine_parity.cpp compares it with a frozen copy of the
# guider.cpp code it came from (the legacy twin, compiled against mechanical
# wx stand-ins; legacy/check_twin.sh diffs it against the source) over seeded
# call sequences. NDEBUG as in the shipped daemon, so the paths past the
# asserts are pinned as they run. std-only.
############################################################################
add_executable(test_guider_state_machine
  ${PHD_TESTS_DIR}/guiding/test_guider_state_machine.cpp
  ${PHD_TESTS_DIR}/guiding/test_guider_state_machine_parity.cpp
  ${PHD_TESTS_DIR}/guiding/legacy/guider_sm_legacy.cpp
  ${phd_src_dir}/guider_state_machine.cpp
  ${phd_src_dir}/guide_move_plan.cpp
)
target_include_directories(test_guider_state_machine PRIVATE ${PHD_TESTS_DIR}/guiding)
target_compile_definitions(test_guider_state_machine PRIVATE NDEBUG)
target_link_libraries(test_guider_state_machine PRIVATE phd_test_common)
set_property(TARGET test_guider_state_machine PROPERTY FOLDER "Unit tests")
add_test(NAME test_guider_state_machine COMMAND test_guider_state_machine)

############################################################################
# test_algorithm_slot  --  algorithm_slot.h, the guard between the worker
# thread's guide computation (Mount::MoveOffset) and the main thread's
# changes to the algorithms and the BLC (set_algo, set_algo_param,
# guiding_assistant_apply, set_backlash_comp; #142 T2b). Built with
# ThreadSanitizer so a race in the pattern fails the test. Not where the
# build already has a sanitizer in CMAKE_CXX_FLAGS (ASan and TSan cannot be
# linked together) or on MSVC; there it builds and runs uninstrumented and
# its BuiltWithThreadSanitizer case is skipped. Run under setarch -R:
# ThreadSanitizer runtimes older than the kernel can fail at startup on a
# mapping in their shadow range when vm.mmap_rnd_bits is high (Ubuntu
# 24.04), and ASLR off keeps every mapping where it expects. A host whose
# kernel VMA size the TSan runtime does not support (Raspberry Pi 5: 47 bits;
# aarch64 TSan takes only 39, 42 and 48) cannot run it at all: the runtime
# prints "unsupported VMA range" and crashes, so the wrapper turns that
# message into exit 77 and CTest reports the test as skipped (#325).
############################################################################
add_executable(test_algorithm_slot
  ${PHD_TESTS_DIR}/guiding/test_algorithm_slot.cpp
)
target_link_libraries(test_algorithm_slot PRIVATE phd_test_common)
set_property(TARGET test_algorithm_slot PROPERTY FOLDER "Unit tests")
set(PHD_ALGORITHM_SLOT_TSAN OFF)
if(NOT MSVC AND NOT CMAKE_CXX_FLAGS MATCHES "-fsanitize=")
  set(PHD_ALGORITHM_SLOT_TSAN ON)
  target_compile_options(test_algorithm_slot PRIVATE -fsanitize=thread -fno-omit-frame-pointer -g)
  target_compile_definitions(test_algorithm_slot PRIVATE PHD_EXPECT_TSAN)
  target_link_options(test_algorithm_slot PRIVATE -fsanitize=thread)
endif()
find_program(PHD_SETARCH setarch)
if(PHD_ALGORITHM_SLOT_TSAN AND PHD_SETARCH AND CMAKE_SYSTEM_NAME STREQUAL "Linux")
  add_test(NAME test_algorithm_slot COMMAND sh -c
    "out=$(\"$@\" 2>&1); rc=$?; printf '%s\\n' \"$out\"; case $out in *'ThreadSanitizer: unsupported VMA range'*) exit 77;; esac; exit $rc"
    sh ${PHD_SETARCH} ${CMAKE_SYSTEM_PROCESSOR} -R $<TARGET_FILE:test_algorithm_slot>)
  set_tests_properties(test_algorithm_slot PROPERTIES SKIP_RETURN_CODE 77)
else()
  add_test(NAME test_algorithm_slot COMMAND test_algorithm_slot)
endif()
set_tests_properties(test_algorithm_slot PROPERTIES ENVIRONMENT "TSAN_OPTIONS=halt_on_error=1:abort_on_error=1:second_deadlock_stack=1")

############################################################################
# test_guiding_rms_baseline  --  a seeded closed-loop guiding simulation
# (#142): sinusoidal PE, drift, seeing, the mount's guide rate and the
# camera's exposure cadence, guided through the REAL calibration_transform,
# guide_algorithm_kernels (Hysteresis on RA, ResistSwitch on Dec, with the
# production defaults) and guide_move_plan. Pins the guided RMS against a
# measured baseline and the unguided RMS, and a flipped calibration
# diverging. std-only.
############################################################################
add_executable(test_guiding_rms_baseline
  ${PHD_TESTS_DIR}/guiding/test_guiding_rms_baseline.cpp
  ${phd_src_dir}/guide_algorithm_kernels.cpp
  ${phd_src_dir}/guide_move_plan.cpp
  ${phd_src_dir}/calibration_transform.cpp
)
target_link_libraries(test_guiding_rms_baseline PRIVATE phd_test_common)
set_property(TARGET test_guiding_rms_baseline PROPERTY FOLDER "Unit tests")
add_test(NAME test_guiding_rms_baseline COMMAND test_guiding_rms_baseline)

############################################################################
# Benchmarks (#142 Tier 4): plain executables with their own main (no GTest
# main), on the same shadow phd.h and include path as the tests.
#
# guide_algorithm_matrix  --  the in-process algorithm matrix: guide_sim
# (tests/benchmark/guide_sim.h, the RMS baseline's closed loop with a choice
# of algorithm per axis and Dec backlash) over the REAL wx-free kernels
# (Hysteresis, ResistSwitch, Lowpass, Lowpass2), calibration_transform and
# guide_move_plan, for each RA/Dec algorithm pair under five sky and mount
# conditions. Checked against the generous ceilings of
# algorithm_matrix_thresholds.csv; the nightly workflow runs it too and puts
# its table in the job summary. A few seconds.
############################################################################
add_library(phd_bench_common INTERFACE)
target_compile_features(phd_bench_common INTERFACE cxx_std_20)
if(MSVC)
  target_compile_options(phd_bench_common INTERFACE /FI${PHD_TESTS_INCLUDE}/phd.h)
else()
  target_compile_options(phd_bench_common INTERFACE -include ${PHD_TESTS_INCLUDE}/phd.h)
endif()
target_include_directories(phd_bench_common INTERFACE
  ${PHD_TESTS_INCLUDE}
  ${phd_src_dir}
  ${PHD_TESTS_DIR}/benchmark
)

add_library(guide_sim STATIC
  ${PHD_TESTS_DIR}/benchmark/guide_sim.cpp
  ${phd_src_dir}/guide_algorithm_kernels.cpp
  ${phd_src_dir}/guide_algorithm_lowpass_math.cpp
  ${phd_src_dir}/guiding_stats.cpp
  ${phd_src_dir}/guide_move_plan.cpp
  ${phd_src_dir}/calibration_transform.cpp
)
target_link_libraries(guide_sim PUBLIC phd_bench_common)
set_property(TARGET guide_sim PROPERTY FOLDER "Unit tests")

add_executable(guide_algorithm_matrix ${PHD_TESTS_DIR}/benchmark/algorithm_matrix.cpp)
target_link_libraries(guide_algorithm_matrix PRIVATE guide_sim)
set_property(TARGET guide_algorithm_matrix PROPERTY FOLDER "Unit tests")
add_test(NAME guide_algorithm_matrix
  COMMAND guide_algorithm_matrix --thresholds ${PHD_TESTS_DIR}/benchmark/algorithm_matrix_thresholds.csv)

############################################################################
# guide_log_replay  --  replays PHD2 guide logs (tests/benchmark/guide_log.h
# reads them) through the same kernels: how many of the logged guide
# distances and pulses the kernels reproduce from the logged offsets, and
# the RMS each algorithm is predicted to leave on the night's reconstructed
# motion. test_guide_log_replay runs it on a trimmed RC51 log
# (tests/benchmark/fixtures) and checks the replay is deterministic and
# reproduces the logged corrections within the log's rounding.
############################################################################
add_library(guide_log_replay_lib STATIC
  ${PHD_TESTS_DIR}/benchmark/guide_log.cpp
  ${PHD_TESTS_DIR}/benchmark/guide_log_replay.cpp
)
target_link_libraries(guide_log_replay_lib PUBLIC guide_sim)
set_property(TARGET guide_log_replay_lib PROPERTY FOLDER "Unit tests")

add_executable(guide_log_replay ${PHD_TESTS_DIR}/benchmark/guide_log_replay_main.cpp)
target_link_libraries(guide_log_replay PRIVATE guide_log_replay_lib)
set_property(TARGET guide_log_replay PROPERTY FOLDER "Unit tests")

add_executable(test_guide_log_replay ${PHD_TESTS_DIR}/benchmark/test_guide_log_replay.cpp)
target_link_libraries(test_guide_log_replay PRIVATE guide_log_replay_lib phd_test_common)
target_compile_definitions(test_guide_log_replay PRIVATE
  GUIDE_LOG_FIXTURE="${PHD_TESTS_DIR}/benchmark/fixtures/rc51_guidelog_2026-11-22.txt")
set_property(TARGET test_guide_log_replay PROPERTY FOLDER "Unit tests")
add_test(NAME test_guide_log_replay COMMAND test_guide_log_replay)
