add_executable(dd_sandbox src/main.cpp)
target_link_libraries(dd_sandbox PRIVATE dd::vulkan)

if(WIN32)
    target_link_libraries(dd_sandbox PRIVATE dd::platform dd::renderer)
    add_custom_target(dd_sandbox_assets
        COMMAND "${CMAKE_COMMAND}" -E copy_directory_if_different
            "${PROJECT_SOURCE_DIR}/assets/models" "$<TARGET_FILE_DIR:dd_sandbox>/assets/models"
        VERBATIM)
    add_dependencies(dd_sandbox dd_sandbox_assets)
endif()
