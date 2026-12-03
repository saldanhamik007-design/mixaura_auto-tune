cmake_minimum_required(VERSION 3.24)
project(MixXaurAutoTune VERSION 0.1.0 LANGUAGES C CXX)

include(FetchContent)
include(CTest)

option(MIXXAUR_BUILD_PLUGIN "Build the VST3 and CLAP plug-ins" ON)

add_library(mixaura_dsp STATIC
    src/dsp/PitchCorrector.cpp
)
target_include_directories(mixaura_dsp PUBLIC src)
target_compile_features(mixaura_dsp PUBLIC cxx_std_17)
set_target_properties(mixaura_dsp PROPERTIES POSITION_INDEPENDENT_CODE ON)

if(MSVC)
    target_compile_options(mixaura_dsp PRIVATE /W4 /permissive-)
else()
    target_compile_options(mixaura_dsp PRIVATE -Wall -Wextra -Wpedantic)
endif()

if(BUILD_TESTING)
    add_executable(mixaura_dsp_tests tests/PitchCorrectorTests.cpp)
    target_link_libraries(mixaura_dsp_tests PRIVATE mixaura_dsp)
    add_test(NAME mixaura_dsp_tests COMMAND mixaura_dsp_tests)
endif()

if(MIXXAUR_BUILD_PLUGIN)
    set(DPF_LIBRARIES OFF CACHE BOOL "" FORCE)
    set(DPF_EXAMPLES OFF CACHE BOOL "" FORCE)
    FetchContent_Declare(
        DPF
        GIT_REPOSITORY https://github.com/DISTRHO/DPF.git
        GIT_TAG 4238e1c7f0351bbe488d79f0899c540543ac7583
        GIT_SHALLOW FALSE
        GIT_SUBMODULES_RECURSE TRUE
    )
    find_package(OpenGL REQUIRED)
    FetchContent_MakeAvailable(DPF)
    add_subdirectory(src/plugin)
endif()
