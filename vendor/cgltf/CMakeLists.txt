add_library(cgltf OBJECT
        ${CMAKE_CURRENT_SOURCE_DIR}/cgltf.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/cgltf.h
        )

target_include_directories(cgltf
        PUBLIC
        "${CMAKE_CURRENT_SOURCE_DIR}"
        )

set_target_properties(cgltf PROPERTIES
        FOLDER vendor/cgltf
        )
