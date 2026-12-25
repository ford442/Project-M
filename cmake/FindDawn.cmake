# FindDawn
#
# Finds an installed Dawn, Google's WebGPU implementation, for the native build of the WebGPU
# device (ENABLE_WEBGPU). scripts/fetch_dawn.sh builds and installs the pinned release; point
# CMAKE_PREFIX_PATH or Dawn_ROOT at its prefix. Dawn's monolithic library installs no CMake
# package of its own.
#
# Defines the target Dawn::webgpu_dawn.

find_path(Dawn_INCLUDE_DIR webgpu/webgpu_cpp.h)
find_library(Dawn_LIBRARY NAMES webgpu_dawn)

include(FindPackageHandleStandardArgs)
find_package_handle_standard_args(Dawn REQUIRED_VARS Dawn_LIBRARY Dawn_INCLUDE_DIR)

if(Dawn_FOUND AND NOT TARGET Dawn::webgpu_dawn)
    add_library(Dawn::webgpu_dawn UNKNOWN IMPORTED)
    set_target_properties(Dawn::webgpu_dawn PROPERTIES
            IMPORTED_LOCATION "${Dawn_LIBRARY}"
            INTERFACE_INCLUDE_DIRECTORIES "${Dawn_INCLUDE_DIR}"
            )
endif()
mark_as_advanced(Dawn_INCLUDE_DIR Dawn_LIBRARY)
