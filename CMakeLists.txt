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

add_executable(mixaura_voice_render tools/RenderVoice.cpp)
target_link_libraries(mixaura_voice_render PRIVATE mixaura_dsp)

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

    if(MSVC)
        set(khronos_root "${DPF_ROOT_DIR}/khronos")
        file(MAKE_DIRECTORY "${khronos_root}/GL" "${khronos_root}/KHR")
        file(DOWNLOAD
            "https://raw.githubusercontent.com/KhronosGroup/OpenGL-Registry/6af574a14089ccfee87efe230ebcdd8742859813/api/GL/glext.h"
            "${khronos_root}/GL/glext.h"
            EXPECTED_HASH SHA256=d7b6f15b1bb209e08bd6ada36983f8bb40429e66c24083aa2474d55205d97047
            TLS_VERIFY ON
        )
        file(DOWNLOAD
            "https://raw.githubusercontent.com/KhronosGroup/EGL-Registry/aa39a34729e6d20b0b982e279c351976a5c91075/api/KHR/khrplatform.h"
            "${khronos_root}/KHR/khrplatform.h"
            EXPECTED_HASH SHA256=7b1e01aaa7ad8f6fc34b5c7bdf79ebf5189bb09e2c4d2e79fc5d350623d11e83
            TLS_VERIFY ON
        )
    endif()

    add_subdirectory(src/plugin)
    if(MSVC)
        target_include_directories(dgl-opengl BEFORE PRIVATE "${khronos_root}")
    endif()
endif()
