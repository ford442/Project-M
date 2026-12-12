# projectm-host-kit (docs/HOST_KIT.md, docs/adr/0003-host-integrations.md): audio in, frames
# out and musical time for applications that embed projectM. It has no GL code of its own:
# GPU readback is the engine's frame_readback.h. Off by default.
if(NOT ENABLE_HOST_KIT)
    return()
endif()

set(PROJECTM_HOST_KIT_EXPORT_HEADER "${CMAKE_CURRENT_BINARY_DIR}/include/projectM-4/projectM_host_kit_export.h")

set(PROJECTM_HOST_KIT_PUBLIC_HEADERS
        "${PROJECTM_HOST_KIT_EXPORT_HEADER}"
        "${CMAKE_CURRENT_SOURCE_DIR}/api/projectM-4/host_kit.h"
        )

add_library(projectM_host_kit
        ${PROJECTM_HOST_KIT_PUBLIC_HEADERS}
        HostKitAudio.cpp
        HostKitOutput.cpp
        HostKitTransport.cpp
        Resampler.cpp
        Resampler.hpp
        SpscRing.hpp
        )

set_target_properties(projectM_host_kit PROPERTIES
        VERSION "${PROJECTM_LIB_VERSION}"
        SOVERSION "${PROJECTM_SO_VERSION}"
        EXPORT_NAME host-kit
        FOLDER libprojectM
        OUTPUT_NAME ${PROJECTM_LIBRARY_BASE_OUTPUT_NAME}-host-kit
        PUBLIC_HEADER "${PROJECTM_HOST_KIT_PUBLIC_HEADERS}"
        )

target_include_directories(projectM_host_kit
        PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}"
        PUBLIC
        $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/api>
        $<BUILD_INTERFACE:${CMAKE_CURRENT_BINARY_DIR}/include>
        "$<INSTALL_INTERFACE:${PROJECTM_INCLUDE_DIR}>"
        )

target_link_libraries(projectM_host_kit
        PUBLIC
        libprojectM::projectM
        )

if(NOT BUILD_SHARED_LIBS)
    target_compile_definitions(projectM_host_kit
            PUBLIC
            PROJECTM_HOST_KIT_STATIC_DEFINE
            )
endif()

include(GenerateExportHeader)

generate_export_header(projectM_host_kit
        BASE_NAME projectM_host_kit
        EXPORT_FILE_NAME "${PROJECTM_HOST_KIT_EXPORT_HEADER}"
        )

add_library(libprojectM::host-kit ALIAS projectM_host_kit)

if(ENABLE_INSTALL)
    install(TARGETS projectM_host_kit
            EXPORT libprojectMHostKit
            LIBRARY DESTINATION "${PROJECTM_LIB_DIR}" COMPONENT Runtime
            RUNTIME DESTINATION "${PROJECTM_RUNTIME_DIR}" COMPONENT Runtime
            ARCHIVE DESTINATION "${PROJECTM_LIB_DIR}" COMPONENT Devel
            PUBLIC_HEADER DESTINATION "${PROJECTM_INCLUDE_DIR}/projectM-4" COMPONENT Devel
            )

    include(CMakePackageConfigHelpers)

    write_basic_package_version_file(
            "${CMAKE_CURRENT_BINARY_DIR}/libprojectMHostKit/projectM4HostKitConfigVersion.cmake"
            VERSION ${PROJECT_VERSION}
            COMPATIBILITY AnyNewerVersion
            )

    configure_package_config_file(projectM4HostKitConfig.cmake.in
            "${CMAKE_CURRENT_BINARY_DIR}/libprojectMHostKit/projectM4HostKitConfig.cmake"
            INSTALL_DESTINATION "${PROJECTM_LIB_DIR}/cmake/projectM4HostKit"
            )

    install(FILES
            "${CMAKE_CURRENT_BINARY_DIR}/libprojectMHostKit/projectM4HostKitConfigVersion.cmake"
            "${CMAKE_CURRENT_BINARY_DIR}/libprojectMHostKit/projectM4HostKitConfig.cmake"
            DESTINATION "${PROJECTM_LIB_DIR}/cmake/projectM4HostKit"
            COMPONENT Devel
            )

    install(EXPORT libprojectMHostKit
            FILE projectM4HostKitTargets.cmake
            NAMESPACE libprojectM::
            DESTINATION "${PROJECTM_LIB_DIR}/cmake/projectM4HostKit"
            COMPONENT Devel
            )
endif()
