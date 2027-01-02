cmake_minimum_required(VERSION 3.21)
project(blackknight_recomp_ios C CXX ASM)
if(APPLE)
  enable_language(OBJCXX)
  set(CMAKE_OBJCXX_STANDARD 17)
  set(CMAKE_OBJCXX_STANDARD_REQUIRED ON)
endif()
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
enable_testing()

# Private builds point this at the generated TU produced on Gabe's PC
# from his own disc; the placeholder keeps public CI linking with zero
# game-derived code. Never commit the real generated sources.
set(BKR_GENERATED_SRC "generated_placeholder/generated_dispatch.cpp"
    CACHE FILEPATH "Generated dispatch TU (private in real builds)")
# Private builds: point at Gabe's generated dir (277 TUs + private
# generated_adapter.cpp). Globbed locally only; never committed.
set(BKR_GENERATED_DIR "" CACHE PATH "Private generated-code dir (optional)")
if(BKR_GENERATED_DIR)
  if(NOT IS_DIRECTORY "${BKR_GENERATED_DIR}")
    message(FATAL_ERROR "BKR_GENERATED_DIR not a directory: ${BKR_GENERATED_DIR}")
  endif()
  file(GLOB_RECURSE BKR_GENERATED_SOURCES "${BKR_GENERATED_DIR}/*.cpp")
  if(NOT BKR_GENERATED_SOURCES)
    message(FATAL_ERROR "No .cpp files in BKR_GENERATED_DIR")
  endif()
else()
  set(BKR_GENERATED_SOURCES "${BKR_GENERATED_SRC}")
endif()

# OBJECT (m37): upstream_hooks.cpp references the fiber backend
# weakly so standalone synthetic links still work; a static archive
# would not pull fiber.o for a weak reference and guest thread
# context switching would silently stay off in real builds.
add_library(bkr_runtime OBJECT
  runtime/platform/ios/fiber.cpp
  runtime/gx/msl_emitter.cpp
  runtime/cpu/upstream_hooks.cpp
  runtime/wiinative/wpad_hle.c
  runtime/wiinative/gx_texture.c
  runtime/wiinative/gx_fifo.c
  runtime/wiinative/disc_fs.c
  runtime/wiinative/gx_metal.c
  runtime/wiinative/gx_softfb.c
  ${BKR_GENERATED_SOURCES})
target_include_directories(bkr_runtime PUBLIC runtime runtime/upstream_shim)
if(NOT MSVC)
  target_compile_options(bkr_runtime PRIVATE -Wall -Wextra)
endif()

if(CMAKE_SYSTEM_PROCESSOR MATCHES "arm64|aarch64|ARM64")
  target_sources(bkr_runtime PRIVATE runtime/platform/ios/fiber_arm64.S)
endif()
if(APPLE)
  # APPLE is true for the macOS host too (Codemagic ctest), not just
  # iOS. metal_renderer.mm (Metal/CAMetalLayer) and ios_platform.mm
  # (Foundation/mach) compile on macOS, but audio_out_ios.mm uses
  # AVAudioSession (API_UNAVAILABLE(macos)) -- include it only for an
  # iOS system; the macOS host links the nullptr audio stub instead.
  # The iOS app itself is built via ios/project.yml (XcodeGen), which
  # always lists audio_out_ios.mm + platform_stubs.cpp (empty on iOS).
  target_sources(bkr_runtime PRIVATE
    runtime/gx/metal_renderer.mm
    runtime/platform/ios/ios_platform.mm)
  if(CMAKE_SYSTEM_NAME STREQUAL "iOS")
    target_sources(bkr_runtime PRIVATE runtime/audio/audio_out_ios.mm)
  else()
    target_sources(bkr_runtime PRIVATE
      runtime/platform/ios/platform_stubs.cpp)
  endif()
  target_link_libraries(bkr_runtime PUBLIC "-framework Metal"
    "-framework QuartzCore" "-framework Foundation"
    "-framework AVFoundation")
else()
  target_sources(bkr_runtime PRIVATE runtime/platform/ios/platform_stubs.cpp)
endif()

foreach(t test_guest_memory test_fiber test_msl_emitter test_milestone1 test_milestone2 test_milestone3 test_milestone4 test_milestone5 test_milestone6 test_milestone7 test_milestone8 test_milestone9 test_milestone10 test_milestone11 test_milestone12 test_milestone13 test_milestone14 test_milestone15 test_milestone16 test_milestone17 test_milestone18 test_milestone19 test_milestone20 test_milestone22 test_milestone23 test_milestone24 test_milestone25 test_milestone26 test_milestone27 test_milestone30 test_milestone33 test_milestone34 test_milestone35 test_milestone36 test_milestone37 test_milestone39 test_milestone40 test_milestone43 test_milestone45 test_milestone46 test_milestone55 test_milestone62 test_milestone63 test_milestone65 test_milestone66 test_milestone67 test_milestone68 test_milestone70 test_milestone71 test_milestone72 test_milestone73 test_milestone74 test_milestone76)
  add_executable(${t} tests/${t}.cpp)
  target_link_libraries(${t} PRIVATE bkr_runtime m)
  if(NOT MSVC)
    # Tests assert; Release defines NDEBUG which would compile every
    # check (and its side effects) out and make ctest vacuous in CI.
    target_compile_options(${t} PRIVATE -UNDEBUG)
  endif()
  add_test(NAME ${t} COMMAND ${t})
endforeach()
find_program(PYTHON3 python3)
if(PYTHON3)
  add_test(NAME test_tools COMMAND ${PYTHON3} ${CMAKE_SOURCE_DIR}/tools/test_tools.py)
  add_test(NAME static_check COMMAND ${PYTHON3} ${CMAKE_SOURCE_DIR}/tools/static_check.py)
endif()
