# generate_binary_resources(<output .cpp> <namespace> <file>...)
#
# Writes a C++ source that defines, for every <file> named <stem>.<ext>,
#     extern const int <stem>_bytes;
#     extern const unsigned char <stem>_data[];
# in <namespace> (a C++ name with ::), holding the file's bytes unchanged. The
# declarations are the caller's own header. Regenerated at build time when a
# file or these scripts change, like generate_shader_resources().
macro(GENERATE_BINARY_RESOURCES _output_file _namespace)
    string(REPLACE ";" "\\;" BINARY_FILES_ARG "${ARGN}")
    add_custom_command(OUTPUT
            "${_output_file}"

            COMMAND ${CMAKE_COMMAND}

            ARGS
            -D "BINARY_FILES=${BINARY_FILES_ARG}"
            -D "NAMESPACE=${_namespace}"
            -D "OUTPUT_FILE=${_output_file}"
            -P "${PROJECTM_SOURCE_DIR}/cmake/GenerateBinaryResourcesScript.cmake"

            WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}
            DEPENDS # Watch the scripts and the files for changes
            ${PROJECTM_SOURCE_DIR}/cmake/GenerateBinaryResources.cmake
            ${PROJECTM_SOURCE_DIR}/cmake/GenerateBinaryResourcesScript.cmake
            ${ARGN}
            )
endmacro()
