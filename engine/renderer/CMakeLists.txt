find_package(glm 1.0.3 QUIET CONFIG)
if(NOT glm_FOUND)
    include(FetchContent)
    set(GLM_BUILD_LIBRARY OFF)
    FetchContent_Declare(glm
        URL https://codeload.github.com/g-truc/glm/tar.gz/refs/tags/1.0.3
        URL_HASH SHA512=0a490f0c79cd4a8ba54f37358f8917cef961dab9e61417c84ae0959c61bc860e5b83f4fb7f27169fb3d08eef1d84131bddde23d60876922310205c901b1273aa
        DOWNLOAD_EXTRACT_TIMESTAMP FALSE
    )
    FetchContent_MakeAvailable(glm)
endif()

set(model_shaders
    "${PROJECT_SOURCE_DIR}/shaders/model.vert"
    "${PROJECT_SOURCE_DIR}/shaders/model.frag"
    "${PROJECT_SOURCE_DIR}/shaders/shadow.vert"
)

foreach(shader IN LISTS model_shaders)
    get_filename_component(shader_name "${shader}" NAME)
    set(shader_dir "${CMAKE_CURRENT_BINARY_DIR}/shaders/$<CONFIG>")
    set(shader_header "${shader_dir}/${shader_name}.inc")
    add_custom_command(
        OUTPUT "${shader_header}"
        COMMAND "${CMAKE_COMMAND}" -E make_directory "${shader_dir}"
        COMMAND Vulkan::glslc --target-env=vulkan1.3 -mfmt=num -o "${shader_header}" "${shader}"
        DEPENDS Vulkan::glslc "${shader}"
        COMMENT "Compiling ${shader_name}"
        VERBATIM
    )
    list(APPEND model_shader_headers "${shader_header}")
endforeach()

add_library(dd_renderer STATIC
    include/dd/renderer/directional_light.h
    include/dd/renderer/model_renderer.h
    include/dd/renderer/model.h
    include/dd/renderer/model_data.h
    include/dd/renderer/model_texture.h
    include/dd/renderer/model_camera.h
    include/dd/renderer/scene.h
    src/scene.cpp
    src/directional_light.cpp
    src/model_camera.cpp
    src/model.cpp
    src/model_data.cpp
    src/gltf_model_data.cpp
    src/camera_gpu_resources.cpp
    src/camera_gpu_resources.h
    src/model_texture.cpp
    src/model_renderer.cpp
    src/model_pass.h
    src/model_pass.cpp
    src/shadow_pass.h
    src/shadow_pass.cpp
    ${model_shaders}
    ${model_shader_headers}
)
add_library(dd::renderer ALIAS dd_renderer)

target_include_directories(dd_renderer PUBLIC include PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/shaders/$<CONFIG>")
target_include_directories(dd_renderer SYSTEM PRIVATE "${PROJECT_SOURCE_DIR}/third_party/stb" "${PROJECT_SOURCE_DIR}/third_party/tinyobjloader" "${PROJECT_SOURCE_DIR}/third_party/cgltf")
target_link_libraries(dd_renderer PUBLIC dd::vulkan glm::glm-header-only)
