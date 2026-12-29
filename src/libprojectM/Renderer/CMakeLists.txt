set(TRANSITION_SHADER_FILES
        TransitionShaders/TransitionShaderBuiltInBurnGlsl330.frag
        TransitionShaders/TransitionShaderBuiltInCircleGlsl330.frag
        TransitionShaders/TransitionShaderBuiltInCubeRotateGlsl330.frag
        TransitionShaders/TransitionShaderBuiltInDreamyGlsl330.frag
        TransitionShaders/TransitionShaderBuiltInGlitchGlsl330.frag
        TransitionShaders/TransitionShaderBuiltInHeatWaveGlsl330.frag
        TransitionShaders/TransitionShaderBuiltInKaleidoscopeGlsl330.frag
        TransitionShaders/TransitionShaderBuiltInLiquidMeltGlsl330.frag
        TransitionShaders/TransitionShaderBuiltInMosaicZoomGlsl330.frag
        TransitionShaders/TransitionShaderBuiltInMotionBlurGlsl330.frag
        TransitionShaders/TransitionShaderBuiltInMultiPassTestGlsl330.frag
        TransitionShaders/TransitionShaderBuiltInPageCurlGlsl330.frag
        TransitionShaders/TransitionShaderBuiltInPixelateGlsl330.frag
        TransitionShaders/TransitionShaderBuiltInPlasmaGlsl330.frag
        TransitionShaders/TransitionShaderBuiltInRadialWipeGlsl330.frag
        TransitionShaders/TransitionShaderBuiltInShatterGlsl330.frag
        TransitionShaders/TransitionShaderBuiltInSimpleBlendGlsl330.frag
        TransitionShaders/TransitionShaderBuiltInSliceSwipeGlsl330.frag
        TransitionShaders/TransitionShaderBuiltInStarWipeGlsl330.frag
        TransitionShaders/TransitionShaderBuiltInSweepGlsl330.frag
        TransitionShaders/TransitionShaderBuiltInTileFlipGlsl330.frag
        TransitionShaders/TransitionShaderBuiltInTunnelGlsl330.frag
        TransitionShaders/TransitionShaderBuiltInWarpGlsl330.frag
        TransitionShaders/TransitionShaderBuiltInWaterDropGlsl330.frag
        TransitionShaders/TransitionShaderBuiltInZoomBlurGlsl330.frag
        TransitionShaders/TransitionVertexShaderGlsl330.vert
        TransitionShaders/TransitionShaderHeaderGlsl330.frag
        TransitionShaders/TransitionShaderMainGlsl330.frag
        )

include(GenerateShaderResources)
generate_shader_resources(${CMAKE_CURRENT_BINARY_DIR}/BuiltInTransitionsResources.hpp
        ${TRANSITION_SHADER_FILES}
        )

# The idle preset's textures (IdleTextures.hpp), embedded byte for byte.
include(GenerateBinaryResources)
generate_binary_resources(${CMAKE_CURRENT_BINARY_DIR}/IdleTextures.cpp libprojectM::Renderer
        IdleTextures/M.tga
        IdleTextures/project.tga
        IdleTextures/headphones.tga
        )

add_library(Renderer OBJECT
        ${CMAKE_CURRENT_BINARY_DIR}/BuiltInTransitionsResources.hpp
        ${CMAKE_CURRENT_BINARY_DIR}/IdleTextures.cpp
        Color.hpp
        CopyTexture.cpp
        CopyTexture.hpp
        Device/DeviceTypes.hpp
        Device/Gl/GlCommandList.cpp
        Device/Gl/GlDevice.cpp
        Device/Gl/GlDevice.hpp
        Device/Gl/GlEnums.cpp
        Device/Gl/GlEnums.hpp
        Device/RenderDevice.cpp
        Device/RenderDevice.hpp
        Device/ResourceStateTracker.cpp
        Device/ResourceStateTracker.hpp
        FeedbackFormat.hpp
        FileScanner.cpp
        FileScanner.hpp
        FlashLimiter.cpp
        FlashLimiter.hpp
        FrameReadback.cpp
        FrameReadback.hpp
        Framebuffer.cpp
        Framebuffer.hpp
        IdleTextures.hpp
        LineRenderer.cpp
        LineRenderer.hpp
        Mesh.cpp
        Mesh.hpp
        MilkdropNoise.cpp
        MilkdropNoise.hpp
        OpenGL.h
        Platform/DynamicLibrary.cpp
        Platform/DynamicLibrary.hpp
        Platform/GladLoader.cpp
        Platform/GladLoader.hpp
        Platform/GLProbe.cpp
        Platform/GLProbe.hpp
        Platform/GLResolver.cpp
        Platform/GLResolver.hpp
        Point.hpp
        PresetTransition.cpp
        RenderGraph.cpp
        RenderGraph.hpp
        PresetTransition.hpp
        RenderContext.hpp
        Sampler.cpp
        Sampler.hpp
        Shader.cpp
        Shader.hpp
        ShaderCache.cpp
        ShaderCache.hpp
        ShaderPrelude.hpp
        ShaderTranspileCache.cpp
        ShaderTranspileCache.hpp
        Texture.cpp
        Texture.hpp
        TextureAttachment.cpp
        TextureAttachment.hpp
        TextureManager.cpp
        TextureManager.hpp
        TextureSamplerDescriptor.cpp
        TextureSamplerDescriptor.hpp
        TextureUV.hpp
        UniformBlocks.cpp
        UniformBlocks.hpp
        UniformRingBuffer.cpp
        UniformRingBuffer.hpp
        TransitionShaderManager.cpp
        TransitionShaderManager.hpp
        VertexInput.hpp
        VertexBuffer.hpp
        VertexBufferUsage.hpp
        VertexIndexArray.cpp
        VertexIndexArray.hpp
        Platform/DynamicLibrary_win32.cpp
        Platform/DynamicLibrary_posix.cpp
        Platform/DynamicLibrary_emscripten.cpp
        Platform/PlatformLibraryNames.hpp
)

target_include_directories(Renderer
        PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}/.."
        "${CMAKE_CURRENT_BINARY_DIR}"
        PUBLIC
        "${CMAKE_CURRENT_SOURCE_DIR}"
        )

target_link_libraries(Renderer
        PRIVATE
        libprojectM::API # For export header
        PUBLIC
        glm::glm
        hlslparser
        stb_image
        glad
        ${PROJECTM_OPENGL_LIBRARIES}
        )

if(ENABLE_WEBGPU)
    # The built-in shaders in WGSL, generated from the GLSL by scripts/generate_builtin_wgsl.py.
    file(GLOB BUILTIN_WGSL_FILES CONFIGURE_DEPENDS RELATIVE "${CMAKE_CURRENT_SOURCE_DIR}"
            "${CMAKE_CURRENT_SOURCE_DIR}/Device/Wgpu/Shaders/*.wgsl"
            )
    generate_binary_resources(${CMAKE_CURRENT_BINARY_DIR}/BuiltinWgsl.cpp libprojectM::Renderer::Device::Wgpu::BuiltinWgsl
            ${BUILTIN_WGSL_FILES}
            )
    target_sources(Renderer
            PRIVATE
            ${CMAKE_CURRENT_BINARY_DIR}/BuiltinWgsl.cpp
            Device/Wgpu/BuiltinShaders.cpp
            Device/Wgpu/BuiltinShaders.hpp
            Device/Wgpu/WgpuCommandList.cpp
            Device/Wgpu/WgpuCommandList.hpp
            Device/Wgpu/WgpuContext.cpp
            Device/Wgpu/WgpuContext.hpp
            Device/Wgpu/WgpuDevice.cpp
            Device/Wgpu/WgpuDevice.hpp
            Device/Wgpu/WgpuEnums.cpp
            Device/Wgpu/WgpuEnums.hpp
            Device/Wgpu/WgslInterface.cpp
            Device/Wgpu/WgslInterface.hpp
            )
    if(ENABLE_EMSCRIPTEN)
        # Dawn's webgpu.h and webgpu_cpp.h over the browser's WebGPU, at the revision the emsdk pins.
        # The bundle's link passes the same flag (src/wasm/CMakeLists.txt).
        target_compile_options(Renderer PUBLIC --use-port=emdawnwebgpu)
        target_sources(Renderer
                PRIVATE
                Device/Wgpu/WgpuCanvas.cpp
                Device/Wgpu/WgpuCanvas.hpp
                )
    else()
        target_link_libraries(Renderer PUBLIC Dawn::webgpu_dawn)
    endif()
endif()

if(PROJECTM_FILESYSTEM_USE_BOOST)
    target_link_libraries(Renderer
        PRIVATE
        ${PROJECTM_FILESYSTEM_LIBRARY}
    )
endif()

if(ENABLE_OPENMP AND OpenMP_CXX_FOUND)
    target_link_libraries(Renderer PUBLIC OpenMP::OpenMP_CXX)
    target_compile_definitions(Renderer PUBLIC PRJM_ENABLE_OPENMP)
endif()

set_target_properties(Renderer PROPERTIES
        FOLDER libprojectM
        )

if(BUILD_SHARED_LIBS)
    if(ENABLE_CXX_INTERFACE)
        target_compile_definitions(Renderer
                PRIVATE
                projectM_api_EXPORTS
                )
    else()
        target_compile_definitions(Renderer
                PRIVATE
                PROJECTM_CXX_STATIC_DEFINE
                )
    endif()
else()
    target_compile_definitions(Renderer
            PRIVATE
            PROJECTM_STATIC_DEFINE
            PROJECTM_CXX_STATIC_DEFINE
            )
endif()
