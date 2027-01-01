find_package(GTest 1.10 REQUIRED NO_MODULE)

# Compile-test C API headers
if(ENABLE_WEBGPU)
    set(PROJECTM_WEBGPU_API_HEADER ${CMAKE_SOURCE_DIR}/src/api/include/projectM-4/render_webgpu.h)
endif()
set(INCLUDE_FILES
        ${CMAKE_SOURCE_DIR}/src/api/include/projectM-4/types.h

        ${CMAKE_SOURCE_DIR}/src/api/include/projectM-4/audio.h
        ${CMAKE_SOURCE_DIR}/src/api/include/projectM-4/callbacks.h
        ${CMAKE_SOURCE_DIR}/src/api/include/projectM-4/core.h
        ${CMAKE_SOURCE_DIR}/src/api/include/projectM-4/debug.h
        ${CMAKE_SOURCE_DIR}/src/api/include/projectM-4/feedback_precision.h
        ${CMAKE_SOURCE_DIR}/src/api/include/projectM-4/frame_readback.h
        ${CMAKE_SOURCE_DIR}/src/api/include/projectM-4/line_rendering.h
        ${CMAKE_SOURCE_DIR}/src/api/include/projectM-4/live_input.h
        ${CMAKE_SOURCE_DIR}/src/api/include/projectM-4/memory.h
        ${CMAKE_SOURCE_DIR}/src/api/include/projectM-4/parameters.h
        ${CMAKE_SOURCE_DIR}/src/api/include/projectM-4/preset_extensions.h
        ${CMAKE_SOURCE_DIR}/src/api/include/projectM-4/preset_prepare.h
        ${CMAKE_SOURCE_DIR}/src/api/include/projectM-4/projectm_perf.h
        ${CMAKE_SOURCE_DIR}/src/api/include/projectM-4/render_opengl.h
        ${CMAKE_SOURCE_DIR}/src/api/include/projectM-4/rhythm.h
        ${CMAKE_SOURCE_DIR}/src/api/include/projectM-4/texture_reload.h
        ${CMAKE_SOURCE_DIR}/src/api/include/projectM-4/touch.h
        ${CMAKE_SOURCE_DIR}/src/api/include/projectM-4/user_sprites.h

        ${PROJECTM_WEBGPU_API_HEADER}

        # Convenience header last, so it doesn't obscure issues with a single header above.
        ${CMAKE_SOURCE_DIR}/src/api/include/projectM-4/projectM.h
        )

get_target_property(API_HEADER_INCLUDE_DIRS libprojectM::API INTERFACE_INCLUDE_DIRECTORIES)

include(TestAPIHeaders)
test_api_headers(TestMainAPIHeaders
        "${API_HEADER_INCLUDE_DIRS}"
        "${INCLUDE_FILES}"
        )

add_executable(projectM-unittest
        CApiNullArgumentTest.cpp
        AudioTexturesTest.cpp
        ColorOutputTest.cpp
        EngineContextTest.cpp
        OfflineRenderTest.cpp
        ExperimentalDepthSamplerTest.cpp
        FinalCompositeMeshTest.cpp
        FloatLiteralTest.cpp
        FeedbackBuffersTest.cpp
        FeedbackPrecisionTest.cpp
        FlashLimiterTest.cpp
        FramebufferTest.cpp
        FrameReadbackTest.cpp
        GltfMeshTest.cpp
        HeadlessGlContext.cpp
        HLSLParserTest.cpp
        HLSLAlternateMultiplyTest.cpp
        HLSLModuloTest.cpp
        MilkdropShaderPreprocessTest.cpp
        EquationCompileErrorTest.cpp
        MilkdropShaderSamplerTest.cpp
        HLSLMilkdropCompatTest.cpp
        HLSLUnusedFunctionTest.cpp
        HLSLPreprocessorTest.cpp
        IdleTexturesTest.cpp
        LineRenderingTest.cpp
        LiveInputTest.cpp
        LoggingTest.cpp
        MeshLayersTest.cpp
        MilkdropShaderCommentParsingTest.cpp
        OpenMPBenchTest.cpp
        PresetPerfBenchTest.cpp
        PresetSwitchSchedulerTest.cpp
        PresetCompatTest.cpp
        PCMTest.cpp
        PresetExtensionsTest.cpp
        PresetFactoryManagerTest.cpp
        PresetFileParserTest.cpp
        PresetTransitionMultiPassTest.cpp
        PresetTransitionStressTest.cpp
        PCMAudioReactivityTest.cpp
        PCMAudioBenchTest.cpp
        PerfGpuStageTest.cpp
        PerPixelEvaluationOrderTest.cpp
        ParticleSystemTest.cpp
        PerPixelGlslLoweringTest.cpp
        PerPixelGpuRenderTest.cpp
        RaymarchPassTest.cpp
        RenderDeviceTest.cpp
        RenderGraphTest.cpp
        RhythmAnalyzerTest.cpp
        RhythmInfoCApi.c
        RhythmInfoV2Test.cpp
        TransitionAllocationTest.cpp
        BeatLockedSwitchTest.cpp
        ShaderCacheTest.cpp
        ShaderGeneratorTest.cpp
        ShaderPassTest.cpp
        ShaderTranspileCacheTest.cpp
        TestDevice.cpp
        TransitionLooksTest.cpp
        UniformBlockLayoutTest.cpp
        UserSpriteApiTest.cpp
        UtilsTest.cpp
        WaveformAlignerTest.cpp
        WgslGeneratorTest.cpp
        $<$<BOOL:${ENABLE_WEBGPU}>:WgpuDeviceTest.cpp>

        $<TARGET_OBJECTS:Audio>
        $<TARGET_OBJECTS:MilkdropPreset>
        $<TARGET_OBJECTS:Renderer>
        $<TARGET_OBJECTS:UserSprites>
        $<TARGET_OBJECTS:hlslparser>
        $<TARGET_OBJECTS:stb_image>
        $<TARGET_OBJECTS:cgltf>
        $<TARGET_OBJECTS:projectM_main>
        )

target_compile_definitions(projectM-unittest
        PRIVATE
        PROJECTM_SOURCE_DIR="${PROJECTM_SOURCE_DIR}"
        PROJECTM_TEST_DATA_DIR="${CMAKE_CURRENT_LIST_DIR}/data"
        PROJECTM_PRESET_TESTS_DIR="${PROJECTM_SOURCE_DIR}/presets/tests"
        PROJECTM_CUSTOM_MILK_FIXED_DIR="${PROJECTM_SOURCE_DIR}/presets/custom"
        PROJECTM_WEEKS_PRESETS_DIR="${PROJECTM_SOURCE_DIR}/presets/weeks"
        )

# Test includes a header file from libprojectM with its full path in the source dir.
target_include_directories(projectM-unittest
        PRIVATE
        "${PROJECTM_SOURCE_DIR}/src/libprojectM"
        "${PROJECTM_SOURCE_DIR}"
        "${PROJECTM_SOURCE_DIR}/vendor/hlslparser/src"
        "${PROJECTM_SOURCE_DIR}/vendor/glad/include"
        )

# The GPU per-pixel tests swap the evaluator's rand() node for a resettable stand-in, which
# needs the same internal tree headers the lowering itself uses (vendored projectM-Eval only).
get_property(PROJECTM_EVAL_INTERNAL_TREE GLOBAL PROPERTY PROJECTM_EVAL_INTERNAL_TREE)
if(PROJECTM_EVAL_INTERNAL_TREE)
    target_compile_definitions(projectM-unittest PRIVATE PROJECTM_EVAL_INTERNAL_TREE_AVAILABLE)
endif()

find_package(OpenGL REQUIRED)

target_link_libraries(projectM-unittest
        PRIVATE
        projectM_main
        projectM::Eval
        glad
        OpenGL::GL
        GTest::gtest
        GTest::gtest_main
        )

if(UNIX AND NOT APPLE AND NOT ANDROID AND NOT EMSCRIPTEN)
    find_package(SDL2 REQUIRED)
    target_link_libraries(projectM-unittest PRIVATE SDL2::SDL2 glad)
endif()

find_program(XVFB_RUN_EXECUTABLE NAMES xvfb-run)
if(XVFB_RUN_EXECUTABLE AND NOT DEFINED ENV{DISPLAY})
    add_test(NAME projectM-unittest
            COMMAND ${XVFB_RUN_EXECUTABLE} -a $<TARGET_FILE:projectM-unittest>)
else()
    add_test(NAME projectM-unittest COMMAND projectM-unittest)
endif()

# The suites that draw through TestDevice, a second time on the WebGPU device. No display needed.
if(ENABLE_WEBGPU)
    add_test(NAME WgpuDeviceSuites
            COMMAND projectM-unittest
            --gtest_filter=RenderDeviceTest.*:FlashLimiterTest.*:FrameReadbackTest.*:PerfGpuStageRenderTest.*:ShaderPassTest.*:TransitionLooks*:FeedbackBuffers*:FeedbackPrecision*:MeshLayers*:RaymarchPass*:ParticleSystem*:ShaderGenerator*:LineRendering*)
    # The device's own tests, most of which compare it with the GL one.
    if(XVFB_RUN_EXECUTABLE AND NOT DEFINED ENV{DISPLAY})
        add_test(NAME WgpuDevice COMMAND ${XVFB_RUN_EXECUTABLE} -a $<TARGET_FILE:projectM-unittest> --gtest_filter=Wgpu*)
    else()
        add_test(NAME WgpuDevice COMMAND projectM-unittest --gtest_filter=Wgpu*)
    endif()
    # With this set, a missing device fails the tests instead of skipping them.
    set_tests_properties(WgpuDevice WgpuDeviceSuites PROPERTIES ENVIRONMENT "PROJECTM_TEST_DEVICE=wgpu")
endif()

# Allows running just the preset compatibility harness via "ctest -R PresetCompat".
add_test(NAME PresetCompat COMMAND projectM-unittest --gtest_filter=*PresetCompat*)

# The feedback loop in 8 bits and in 16-bit float (#427): trails that fade to black, limits, fallbacks.
if(XVFB_RUN_EXECUTABLE AND NOT DEFINED ENV{DISPLAY})
    add_test(NAME FeedbackPrecision
            COMMAND ${XVFB_RUN_EXECUTABLE} -a $<TARGET_FILE:projectM-unittest>
            --gtest_filter=*FeedbackPrecision*)
else()
    add_test(NAME FeedbackPrecision
            COMMAND projectM-unittest --gtest_filter=*FeedbackPrecision*)
endif()

# GPU per-pixel compiler: CPU evaluator vs. the generated shader (see
# docs/GPU_PERPIXEL_EVAL.md). Needs a GL context, so it follows the xvfb pattern.
if(XVFB_RUN_EXECUTABLE AND NOT DEFINED ENV{DISPLAY})
    add_test(NAME PerPixelGlslLowering
            COMMAND ${XVFB_RUN_EXECUTABLE} -a $<TARGET_FILE:projectM-unittest>
            --gtest_filter=*PerPixelGlslLowering*)
else()
    add_test(NAME PerPixelGlslLowering
            COMMAND projectM-unittest --gtest_filter=*PerPixelGlslLowering*)
endif()

# End-to-end: the same preset rendered on the CPU and GPU per-pixel paths.
if(XVFB_RUN_EXECUTABLE AND NOT DEFINED ENV{DISPLAY})
    add_test(NAME PerPixelGpuRender
            COMMAND ${XVFB_RUN_EXECUTABLE} -a $<TARGET_FILE:projectM-unittest>
            --gtest_filter=*PerPixelGpuRender*)
else()
    add_test(NAME PerPixelGpuRender
            COMMAND projectM-unittest --gtest_filter=*PerPixelGpuRender*)
endif()

# Per-pixel evaluation order: the classification, and 1 vs 4 OpenMP threads over presets/tests/
# rendering the same pixels (#352 C). The thread half skips without ENABLE_OPENMP.
if(XVFB_RUN_EXECUTABLE AND NOT DEFINED ENV{DISPLAY})
    add_test(NAME PerPixelThreadEquivalence
            COMMAND ${XVFB_RUN_EXECUTABLE} -a $<TARGET_FILE:projectM-unittest>
            --gtest_filter=PerPixelEvaluationOrder*:PerPixelThreadEquivalence*)
else()
    add_test(NAME PerPixelThreadEquivalence
            COMMAND projectM-unittest --gtest_filter=PerPixelEvaluationOrder*:PerPixelThreadEquivalence*)
endif()

# Multi-pass transition tests (subset of projectM-unittest).
if(XVFB_RUN_EXECUTABLE AND NOT DEFINED ENV{DISPLAY})
    add_test(NAME PresetTransitionMultiPass
            COMMAND ${XVFB_RUN_EXECUTABLE} -a $<TARGET_FILE:projectM-unittest>
            --gtest_filter=*PresetTransitionMultiPass*)
else()
    add_test(NAME PresetTransitionMultiPass
            COMMAND projectM-unittest --gtest_filter=*PresetTransitionMultiPass*)
endif()

# Rapid-switch / interrupt stress tests (subset of projectM-unittest).
if(XVFB_RUN_EXECUTABLE AND NOT DEFINED ENV{DISPLAY})
    add_test(NAME PresetTransitionStress
            COMMAND ${XVFB_RUN_EXECUTABLE} -a $<TARGET_FILE:projectM-unittest>
            --gtest_filter=*PresetTransitionStress*)
else()
    add_test(NAME PresetTransitionStress
            COMMAND projectM-unittest --gtest_filter=*PresetTransitionStress*)
endif()
