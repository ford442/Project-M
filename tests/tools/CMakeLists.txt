if(NOT TARGET projectm-render)
    return()
endif()

# Issue acceptance check: 10 s of FLAC rendered twice gives the same pixels.
add_test(NAME ProjectmRenderDeterministic
        COMMAND ${CMAKE_COMMAND}
        -DRENDER=$<TARGET_FILE:projectm-render>
        -DPRESET=${PROJECTM_SOURCE_DIR}/presets/tests/300-beatdetect-bassmidtreb.milk
        -DAUDIO=${CMAKE_CURRENT_SOURCE_DIR}/data/beat-10s.flac
        -P ${CMAKE_CURRENT_SOURCE_DIR}/RenderTwice.cmake
        )

# --mp4 gives ffmpeg every frame, and fails cleanly without it.
add_test(NAME ProjectmRenderMp4
        COMMAND ${CMAKE_COMMAND}
        -DRENDER=$<TARGET_FILE:projectm-render>
        -DPRESET=${PROJECTM_SOURCE_DIR}/presets/tests/300-beatdetect-bassmidtreb.milk
        -DAUDIO=${CMAKE_CURRENT_SOURCE_DIR}/data/beat-10s.flac
        -DWORK_DIR=${CMAKE_CURRENT_BINARY_DIR}/mp4
        -P ${CMAKE_CURRENT_SOURCE_DIR}/RenderMp4.cmake
        )

# Render passes (B1.5): every draw in a pass, no copies inside one, over presets/tests.
add_test(NAME RenderPassValidation
        COMMAND ${CMAKE_COMMAND}
        -DRENDER=$<TARGET_FILE:projectm-render>
        -DPRESET_DIR=${PROJECTM_SOURCE_DIR}/presets/tests
        -DAUDIO=${CMAKE_CURRENT_SOURCE_DIR}/data/beat-10s.flac
        -P ${CMAKE_CURRENT_SOURCE_DIR}/PassValidation.cmake
        )

# The same on the WebGPU device, where a pass violation would be a validation error.
if(ENABLE_WEBGPU)
    add_test(NAME RenderPassValidationWgpu
            COMMAND ${CMAKE_COMMAND}
            -DRENDER=$<TARGET_FILE:projectm-render>
            -DPRESET_DIR=${PROJECTM_SOURCE_DIR}/presets/tests
            -DAUDIO=${CMAKE_CURRENT_SOURCE_DIR}/data/beat-10s.flac
            -DDEVICE=wgpu
            -P ${CMAKE_CURRENT_SOURCE_DIR}/PassValidation.cmake
            )
endif()
