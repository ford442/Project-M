# The smallest host: builds against the *installed* projectM4 + projectM4HostKit packages,
# exactly as an integration in its own repository would, and exercises the parts of the host
# kit that need no GL context. CI builds and runs it after installing (build_linux.yml), so a
# change to the installed headers, the package files or the C API that breaks a consumer fails
# here. Integrations under integrations/ start from this file.
cmake_minimum_required(VERSION 3.21)

project(host-kit-smoke LANGUAGES C CXX)

find_package(projectM4 REQUIRED)
find_package(projectM4HostKit REQUIRED)

add_executable(host-kit-smoke main.c)
set_target_properties(host-kit-smoke PROPERTIES C_STANDARD 99 C_STANDARD_REQUIRED ON C_EXTENSIONS OFF)
target_link_libraries(host-kit-smoke PRIVATE libprojectM::host-kit libprojectM::projectM)
if(UNIX)
    target_link_libraries(host-kit-smoke PRIVATE m) # sin() in main.c
endif()

enable_testing()
add_test(NAME host-kit-smoke COMMAND host-kit-smoke)
