add_executable(dd_sandbox src/main.cpp)
target_link_libraries(dd_sandbox PRIVATE dd::vulkan)

if(WIN32)
    target_sources(dd_sandbox PRIVATE sandbox.manifest)
    target_link_libraries(dd_sandbox PRIVATE dd::platform dd::renderer)
    add_custom_target(dd_sandbox_assets
        COMMAND "${CMAKE_COMMAND}"
            "-DASSET_SOURCE=${PROJECT_SOURCE_DIR}/assets"
            "-DASSET_DESTINATION=$<TARGET_FILE_DIR:dd_sandbox>/assets"
            -P "${CMAKE_CURRENT_SOURCE_DIR}/copy_assets.cmake"
        VERBATIM)
    add_dependencies(dd_sandbox dd_sandbox_assets)
endif()
