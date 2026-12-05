cmake_minimum_required(VERSION 3.22)
project(ScamMixer VERSION 1.0.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

option(SCAMMIXER_BUILD_TESTS "Build ScamMixer C++ DSP & Mixer unit/stress tests" ON)

if(MSVC)
    add_compile_options(/W4 /permissive- /Zc:__cplusplus)
    add_compile_options($<$<CONFIG:Release>:/Oi> $<$<CONFIG:Release>:/Ot> $<$<CONFIG:Release>:/Gw> $<$<CONFIG:Release>:/GF> $<$<CONFIG:Release>:/GL>)
    add_compile_definitions(_UNICODE UNICODE NOMINMAX WIN32_LEAN_AND_MEAN)
else()
    add_compile_options(-Wall -Wextra -Wpedantic)
endif()

# Portable DSP & Mixer core (compiles on both Windows and Linux for CI/unit testing)
add_library(scammixer_core STATIC
    engine/src/DspUtils.cpp
    engine/src/AdaptiveResampler.cpp
    engine/src/MixerCore.cpp
    engine/src/Uac1Device.cpp
    engine/src/UsbipProtocol.cpp
)
target_include_directories(scammixer_core PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}/engine/include
)
if(MSVC)
    set_target_properties(scammixer_core PROPERTIES
        STATIC_LIBRARY_OPTIONS "$<$<CONFIG:Release>:/LTCG>"
    )
endif()

if(WIN32)
    # Full Windows Real-Time Audio Engine DLL (WASAPI Shared/Exclusive + ASIO + USB/IP UAC1 Virtual Bridge)
    add_library(ScamMixer.Engine SHARED
        engine/src/DeviceManagerWin.cpp
        engine/src/WasapiBackendWin.cpp
        engine/src/AsioBackendWin.cpp
        engine/src/TelemetryShmWin.cpp
        engine/src/VirtualAudioBridgeWin.cpp
        engine/src/AudioEngine.cpp
        engine/src/EngineApi.cpp
    )
    target_compile_definitions(ScamMixer.Engine PRIVATE SCAMMIXER_EXPORTS)
    target_link_libraries(ScamMixer.Engine PRIVATE
        scammixer_core
        ole32
        uuid
        avrt
        mmdevapi
        ksuser
        winmm
        ws2_32
    )
    if(MSVC)
        target_link_options(ScamMixer.Engine PRIVATE $<$<CONFIG:Release>:/LTCG> $<$<CONFIG:Release>:/OPT:REF> $<$<CONFIG:Release>:/OPT:ICF>)
    endif()
    set_target_properties(ScamMixer.Engine PROPERTIES
        OUTPUT_NAME "ScamMixer.Engine"
        RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin"
        LIBRARY_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin"
    )
endif()

if(SCAMMIXER_BUILD_TESTS)
    enable_testing()
    add_subdirectory(tests)
endif()
