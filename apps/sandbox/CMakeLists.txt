add_executable(dd_sandbox src/main.cpp)
target_link_libraries(dd_sandbox PRIVATE dd::vulkan)

if(WIN32)
    target_link_libraries(dd_sandbox PRIVATE dd::platform dd::renderer)
    set(model_dir "${PROJECT_SOURCE_DIR}/assets/models/viking_room")
    add_custom_target(dd_sandbox_assets
        COMMAND "${CMAKE_COMMAND}" -E make_directory "$<TARGET_FILE_DIR:dd_sandbox>/assets/models/viking_room"
        COMMAND "${CMAKE_COMMAND}" -E copy_if_different
            "${model_dir}/viking_room.obj" "${model_dir}/viking_room.mtl" "${model_dir}/viking_room.png"
            "${model_dir}/CREDITS.md" "$<TARGET_FILE_DIR:dd_sandbox>/assets/models/viking_room"
        VERBATIM)
    add_dependencies(dd_sandbox dd_sandbox_assets)
endif()
