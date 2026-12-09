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
    "${PROJECT_SOURCE_DIR}/shaders/lighting.vert"
    "${PROJECT_SOURCE_DIR}/shaders/lighting.frag"
    "${PROJECT_SOURCE_DIR}/shaders/taa.frag"
    "${PROJECT_SOURCE_DIR}/shaders/shadow.vert"
    "${PROJECT_SOURCE_DIR}/shaders/shadow.frag"
    "${PROJECT_SOURCE_DIR}/shaders/transparent.vert"
    "${PROJECT_SOURCE_DIR}/shaders/transparent.frag"
    "${PROJECT_SOURCE_DIR}/shaders/geometry.vert"
    "${PROJECT_SOURCE_DIR}/shaders/geometry.frag"
)
set(model_shader_includes
    "${PROJECT_SOURCE_DIR}/shaders/model_vertex.glsl"
    "${PROJECT_SOURCE_DIR}/shaders/surface_lighting.glsl"
    "${PROJECT_SOURCE_DIR}/shaders/camera.glsl"
    "${PROJECT_SOURCE_DIR}/shaders/mapped_normal.glsl"
    "${PROJECT_SOURCE_DIR}/shaders/material_alpha.glsl"
)

foreach(shader IN LISTS model_shaders)
    get_filename_component(shader_name "${shader}" NAME)
    set(shader_dir "${CMAKE_CURRENT_BINARY_DIR}/shaders/$<CONFIG>")
    set(shader_header "${shader_dir}/${shader_name}.inc")
    add_custom_command(
        OUTPUT "${shader_header}"
        COMMAND "${CMAKE_COMMAND}" -E make_directory "${shader_dir}"
        COMMAND Vulkan::glslc --target-env=vulkan1.3 -mfmt=num -o "${shader_header}" "${shader}"
        DEPENDS Vulkan::glslc "${shader}" ${model_shader_includes}
        COMMENT "Compiling ${shader_name}"
        VERBATIM
    )
    list(APPEND model_shader_headers "${shader_header}")
endforeach()

add_library(dd_renderer STATIC
    include/dd/renderer/directional_light.h
    include/dd/renderer/scene_renderer.h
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
    src/scene_renderer.cpp
    src/draw_scene_models.h
    src/draw_scene_models.cpp
    src/geometry_pass.h
    src/geometry_pass.cpp
    src/transparent_pass.h
    src/transparent_pass.cpp
    src/directional_light_constants.h
    src/lighting_pass.h
    src/lighting_pass.cpp
    src/taa_pass.h
    src/taa_pass.cpp
    src/shadow_pass.h
    src/shadow_pass.cpp
    ${model_shaders}
    ${model_shader_includes}
    ${model_shader_headers}
)
add_library(dd::renderer ALIAS dd_renderer)

target_include_directories(dd_renderer PUBLIC include PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/shaders/$<CONFIG>")
target_include_directories(dd_renderer SYSTEM PRIVATE "${PROJECT_SOURCE_DIR}/third_party/stb" "${PROJECT_SOURCE_DIR}/third_party/tinyobjloader" "${PROJECT_SOURCE_DIR}/third_party/cgltf")
target_link_libraries(dd_renderer PUBLIC dd::vulkan glm::glm-header-only)
