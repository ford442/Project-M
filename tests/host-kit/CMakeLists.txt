# projectm-host-kit tests (docs/HOST_KIT.md). Links the libraries the way a host does
# (libprojectM::projectM + libprojectM::host-kit), not the engine's object files.
if(NOT ENABLE_HOST_KIT)
    return()
endif()

find_package(GTest 1.10 REQUIRED NO_MODULE)
find_package(OpenGL REQUIRED)

add_executable(projectM-host-kit-test
        HostKitAudioTest.cpp
        HostKitOutputTest.cpp
        HostKitThreadingTest.cpp
        HostKitTestSupport.hpp
        "${PROJECTM_SOURCE_DIR}/tests/libprojectM/HeadlessGlContext.cpp"
        )

target_compile_definitions(projectM-host-kit-test
        PRIVATE
        PROJECTM_PRESET_TESTS_DIR="${PROJECTM_SOURCE_DIR}/presets/tests"
        )

target_include_directories(projectM-host-kit-test
        PRIVATE
        "${PROJECTM_SOURCE_DIR}/tests/libprojectM"
        )

target_link_libraries(projectM-host-kit-test
        PRIVATE
        libprojectM::host-kit
        libprojectM::projectM
        glad
        OpenGL::GL
        GTest::gtest
        GTest::gtest_main
        )

if(UNIX AND NOT APPLE AND NOT ANDROID AND NOT EMSCRIPTEN)
    find_package(SDL2 REQUIRED)
    target_link_libraries(projectM-host-kit-test PRIVATE SDL2::SDL2)
endif()

find_program(XVFB_RUN_EXECUTABLE NAMES xvfb-run)
if(XVFB_RUN_EXECUTABLE AND NOT DEFINED ENV{DISPLAY})
    add_test(NAME HostKit COMMAND ${XVFB_RUN_EXECUTABLE} -a $<TARGET_FILE:projectM-host-kit-test>)
else()
    add_test(NAME HostKit COMMAND projectM-host-kit-test)
endif()

# Everything again with a WebGPU context as the host's.
if(ENABLE_WEBGPU)
    add_test(NAME HostKitWgpu COMMAND projectM-host-kit-test)
    set_tests_properties(HostKitWgpu PROPERTIES ENVIRONMENT "PROJECTM_TEST_DEVICE=wgpu")
endif()

if(USE_GLES)
    target_compile_definitions(projectM-host-kit-test PRIVATE USE_GLES)
endif()

# Visual Studio puts every target in its own directory; the test needs the two DLLs beside it.
if(WIN32 AND BUILD_SHARED_LIBS)
    add_custom_command(TARGET projectM-host-kit-test POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E copy_if_different $<TARGET_RUNTIME_DLLS:projectM-host-kit-test> $<TARGET_FILE_DIR:projectM-host-kit-test>
            COMMAND_EXPAND_LISTS
            )
endif()
