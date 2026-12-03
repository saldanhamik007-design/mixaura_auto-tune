dpf_add_plugin(mix_xaur_autotune
    TARGETS vst3 clap
    UI_TYPE opengl
    FILES_DSP
        MixXaurAutoTunePlugin.cpp
    FILES_UI
        MixXaurAutoTuneUI.cpp
)

dpf_add_plugin(mix_xaur_autotune_mono
    TARGETS vst3 clap
    UI_TYPE opengl
    FILES_DSP
        MixXaurAutoTunePlugin.cpp
    FILES_UI
        MixXaurAutoTuneUI.cpp
)

function(configure_mixaura_plugin target)
    target_include_directories(${target} PUBLIC
        "${CMAKE_CURRENT_SOURCE_DIR}"
        "${PROJECT_SOURCE_DIR}/src"
    )
    target_link_libraries(${target}-dsp PUBLIC mixaura_dsp)
    target_link_libraries(${target}-ui PUBLIC mixaura_dsp)
    target_compile_features(${target} PUBLIC cxx_std_17)

    if(MSVC)
        target_compile_options(${target}-dsp PRIVATE /W4 /permissive-)
        target_compile_options(${target}-ui PRIVATE /W4 /permissive-)
    else()
        target_compile_options(${target}-dsp PRIVATE -Wall -Wextra -Wpedantic)
        target_compile_options(${target}-ui PRIVATE -Wall -Wextra)
    endif()
endfunction()

configure_mixaura_plugin(mix_xaur_autotune)
configure_mixaura_plugin(mix_xaur_autotune_mono)
target_compile_definitions(mix_xaur_autotune_mono PUBLIC MIXXAUR_MONO_BUILD=1)
