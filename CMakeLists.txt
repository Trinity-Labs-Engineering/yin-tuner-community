cmake_minimum_required(VERSION 3.22)
project(HoustonTuner VERSION 1.0.0)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

message(STATUS "Configuring for processor: ${CMAKE_SYSTEM_PROCESSOR}")

# ── JUCE ──────────────────────────────────────────────────────────────────────
# Resolve ~ manually because CMake does not expand shell tildes
set(JUCE_DIR_DEFAULT "$ENV{HOME}/juce")
set(JUCE_DIR "${JUCE_DIR_DEFAULT}" CACHE PATH "Path to the JUCE checkout")
if(NOT EXISTS "${JUCE_DIR}/CMakeLists.txt")
    message(FATAL_ERROR
        "JUCE not found at ${JUCE_DIR}. "
        "Clone it with: git clone https://github.com/juce-framework/JUCE ~/juce")
endif()
add_subdirectory("${JUCE_DIR}" JUCE)

# ── cpp-httplib ───────────────────────────────────────────────────────────────
set(HTTPLIB_DIR_DEFAULT "$ENV{HOME}/cpp-httplib")
set(HTTPLIB_DIR "${HTTPLIB_DIR_DEFAULT}" CACHE PATH "Path to the cpp-httplib checkout")
if(NOT EXISTS "${HTTPLIB_DIR}/httplib.h")
    message(FATAL_ERROR
        "cpp-httplib not found at ${HTTPLIB_DIR}. "
        "Clone it with: git clone https://github.com/yhirose/cpp-httplib ~/cpp-httplib")
endif()

# ── JACK ──────────────────────────────────────────────────────────────────────
find_library(JACK_LIBRARY NAMES jack REQUIRED)
if(NOT JACK_LIBRARY)
    message(FATAL_ERROR "libjack was not found. Install JACK development headers/libraries first.")
endif()

# ── Target ────────────────────────────────────────────────────────────────────
juce_add_console_app(HoustonTunerService
    PRODUCT_NAME "HoustonTuner"
    VERSION      "1.0.0"
)

set_target_properties(HoustonTunerService PROPERTIES
    OUTPUT_NAME "houston_tuner_service"
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin"
)

target_sources(HoustonTunerService PRIVATE
    src/Main.cpp
    src/engine/TunerEngine.cpp
    src/engine/TunerEngine.h
    src/http/HttpApiServer.cpp
    src/http/HttpApiServer.h
    src/yin/YinTracker.cpp
    src/yin/YinTracker.h
    src/yin/PitchTracker.cpp
    src/yin/PitchTracker.h
)

target_include_directories(HoustonTunerService PRIVATE
    src
    "${HTTPLIB_DIR}"
)

target_compile_definitions(HoustonTunerService PRIVATE
    JUCE_WEB_BROWSER=0
    JUCE_USE_CURL=0
    JUCE_DISPLAY_SPLASH_SCREEN=0
)

target_link_libraries(HoustonTunerService PRIVATE
    juce::juce_audio_devices
    juce::juce_core
    ${JACK_LIBRARY}
)

# ── Build-type flags ──────────────────────────────────────────────────────────
target_compile_options(HoustonTunerService PRIVATE
    $<$<CONFIG:Release>:-O3 -DNDEBUG>
    $<$<CONFIG:Debug>:-O0 -g>
)

include(CTest)
if(BUILD_TESTING)
    add_executable(YinTrackerTests
        tests/YinTrackerTests.cpp
        src/yin/YinTracker.cpp
        src/yin/PitchTracker.cpp
    )
    target_include_directories(YinTrackerTests PRIVATE src)
    add_test(NAME YinTrackerTests COMMAND YinTrackerTests)
endif()
