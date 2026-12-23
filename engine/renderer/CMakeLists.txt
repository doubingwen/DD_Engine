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
    "${PROJECT_SOURCE_DIR}/shaders/surfel_update_prepare.comp"
    "${PROJECT_SOURCE_DIR}/shaders/surfel_update.comp"
    "${PROJECT_SOURCE_DIR}/shaders/surfel_grid_prepare.comp"
    "${PROJECT_SOURCE_DIR}/shaders/surfel_grid_count.comp"
    "${PROJECT_SOURCE_DIR}/shaders/surfel_grid_allocate.comp"
    "${PROJECT_SOURCE_DIR}/shaders/surfel_grid_fill.comp"
    "${PROJECT_SOURCE_DIR}/shaders/surfel_generate.comp"
    "${PROJECT_SOURCE_DIR}/shaders/surfel_generate_sleeping.comp"
    "${PROJECT_SOURCE_DIR}/shaders/surfel_ray_allocate.comp"
    "${PROJECT_SOURCE_DIR}/shaders/surfel_ray.comp"
    "${PROJECT_SOURCE_DIR}/shaders/surfel_integrate.comp"
    "${PROJECT_SOURCE_DIR}/shaders/surfel_visualize.vert"
    "${PROJECT_SOURCE_DIR}/shaders/surfel_visualize.frag"
    "${PROJECT_SOURCE_DIR}/shaders/surfel_gather.frag"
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
    "${PROJECT_SOURCE_DIR}/shaders/gbuffer_read.glsl"
    "${PROJECT_SOURCE_DIR}/shaders/model_vertex.glsl"
    "${PROJECT_SOURCE_DIR}/shaders/surface_lighting.glsl"
    "${PROJECT_SOURCE_DIR}/shaders/camera.glsl"
    "${PROJECT_SOURCE_DIR}/shaders/mapped_normal.glsl"
    "${PROJECT_SOURCE_DIR}/shaders/material_alpha.glsl"
)
set(surfel_grid_includes
    "${PROJECT_SOURCE_DIR}/shaders/surfel_grid_config.h"
    "${PROJECT_SOURCE_DIR}/shaders/surfel_grid.glsl"
    "${PROJECT_SOURCE_DIR}/shaders/surfel_grid_buffers.glsl"
    "${PROJECT_SOURCE_DIR}/shaders/surfel_grid_visit.glsl"
)

foreach(shader IN LISTS model_shaders)
    get_filename_component(shader_name "${shader}" NAME)
    set(shader_dir "${CMAKE_CURRENT_BINARY_DIR}/shaders/$<CONFIG>")
    set(shader_header "${shader_dir}/${shader_name}.inc")
    set(spirv_options)
    set(extra_includes)
    if(shader_name STREQUAL "lighting.frag" OR shader_name STREQUAL "surfel_ray.comp")
        list(APPEND extra_includes "${PROJECT_SOURCE_DIR}/shaders/environment.glsl")
    endif()
    if(shader_name STREQUAL "surfel_ray.comp")
        list(APPEND extra_includes "${PROJECT_SOURCE_DIR}/shaders/surfel_emitter.glsl")
    endif()
    if(shader_name STREQUAL "lighting.frag" OR shader_name STREQUAL "transparent.frag"
       OR shader_name STREQUAL "surfel_ray.comp")
        list(APPEND extra_includes "${PROJECT_SOURCE_DIR}/shaders/local_lights.glsl")
    endif()
    if(shader_name MATCHES "^surfel_")
        list(APPEND extra_includes "${PROJECT_SOURCE_DIR}/shaders/surfel.glsl")
    endif()
    if(shader_name STREQUAL "lighting.frag" OR shader_name STREQUAL "surfel_gather.frag")
        list(APPEND extra_includes "${PROJECT_SOURCE_DIR}/shaders/surfel_upsample.glsl")
    endif()
    if(shader_name STREQUAL "surfel_ray.comp" OR shader_name STREQUAL "surfel_integrate.comp"
       OR shader_name STREQUAL "surfel_generate.comp")
        list(APPEND extra_includes "${PROJECT_SOURCE_DIR}/shaders/surfel_depth.glsl")
    endif()
    if(shader_name STREQUAL "surfel_ray.comp" OR shader_name STREQUAL "surfel_ray_allocate.comp")
        list(APPEND extra_includes "${PROJECT_SOURCE_DIR}/shaders/surfel_grid_config.h"
                                   "${PROJECT_SOURCE_DIR}/shaders/surfel_ray_budget.h")
    elseif(shader_name STREQUAL "surfel_update_prepare.comp")
        list(APPEND extra_includes "${PROJECT_SOURCE_DIR}/shaders/surfel_grid_config.h")
    elseif(shader_name MATCHES "^surfel_grid_")
        list(APPEND extra_includes ${surfel_grid_includes})
    elseif(shader_name MATCHES "^surfel_generate" OR shader_name STREQUAL "surfel_update.comp"
           OR shader_name STREQUAL "surfel_integrate.comp")
        list(APPEND extra_includes "${PROJECT_SOURCE_DIR}/shaders/surfel_grid_config.h"
                                   "${PROJECT_SOURCE_DIR}/shaders/surfel_grid.glsl")
        if(shader_name STREQUAL "surfel_integrate.comp")
            list(APPEND extra_includes "${PROJECT_SOURCE_DIR}/shaders/surfel_msme.glsl")
        elseif(shader_name MATCHES "^surfel_generate")
            list(APPEND extra_includes "${PROJECT_SOURCE_DIR}/shaders/surfel_spawn.glsl")
        endif()
    endif()
    if(shader_name MATCHES "[.]comp$")
        # 使用固定 LocalSize，无需额外启用 maintenance4 的 LocalSizeId。
        set(spirv_options --target-spv=spv1.5)
    endif()
    add_custom_command(
        OUTPUT "${shader_header}"
        COMMAND "${CMAKE_COMMAND}" -E make_directory "${shader_dir}"
        COMMAND Vulkan::glslc --target-env=vulkan1.3 ${spirv_options} -mfmt=num -o "${shader_header}" "${shader}"
        DEPENDS Vulkan::glslc "${shader}" ${model_shader_includes} ${extra_includes}
        COMMENT "Compiling ${shader_name}"
        VERBATIM
    )
    list(APPEND model_shader_headers "${shader_header}")
    # 局部光直射阴影使用 Ray Query。没有 TLAS 时保留普通片段着色器。
    if(shader_name STREQUAL "lighting.frag" OR shader_name STREQUAL "transparent.frag")
        set(light_variants shadows)
        if(shader_name STREQUAL "lighting.frag")
            list(APPEND light_variants shadows_bounce)
        endif()
        foreach(variant IN LISTS light_variants)
            set(light_header "${shader_dir}/${shader_name}.${variant}.inc")
            set(light_options -DDD_LOCAL_SHADOWS=1)
            if(variant STREQUAL "shadows_bounce")
                list(APPEND light_options -DDD_SURFEL_BOUNCE=1)
            endif()
            add_custom_command(
                OUTPUT "${light_header}"
                COMMAND "${CMAKE_COMMAND}" -E make_directory "${shader_dir}"
                COMMAND Vulkan::glslc --target-env=vulkan1.3 ${light_options} -mfmt=num -o "${light_header}" "${shader}"
                DEPENDS Vulkan::glslc "${shader}" ${model_shader_includes} ${extra_includes}
                COMMENT "Compiling ${shader_name} (${variant})"
                VERBATIM
            )
            list(APPEND model_shader_headers "${light_header}")
        endforeach()
    endif()
    # 能绑定 10 个存储缓冲时可查缓存，第 11 个用于休眠补点，第 12 个用于射线引导。
    if(shader_name STREQUAL "surfel_ray.comp")
        foreach(variant IN ITEMS cache sleeping guiding)
            set(cache_header "${shader_dir}/surfel_ray.comp.${variant}.inc")
            set(cache_options -DDD_SURFEL_BOUNCE=1 -DDD_SURFEL_CACHE=1)
            if(variant STREQUAL "sleeping" OR variant STREQUAL "guiding")
                list(APPEND cache_options -DDD_SURFEL_SLEEPING=1)
            endif()
            if(variant STREQUAL "guiding")
                list(APPEND cache_options -DDD_SURFEL_GUIDING=1)
            endif()
            add_custom_command(
                OUTPUT "${cache_header}"
                COMMAND "${CMAKE_COMMAND}" -E make_directory "${shader_dir}"
                COMMAND Vulkan::glslc --target-env=vulkan1.3 ${spirv_options} ${cache_options}
                        -mfmt=num -o "${cache_header}" "${shader}"
                DEPENDS Vulkan::glslc "${shader}" ${model_shader_includes} ${extra_includes}
                        "${PROJECT_SOURCE_DIR}/shaders/surfel_grid.glsl"
                        "${PROJECT_SOURCE_DIR}/shaders/surfel_bounce.glsl"
                        "${PROJECT_SOURCE_DIR}/shaders/surfel_bounce_cache.glsl"
                        "${PROJECT_SOURCE_DIR}/shaders/surfel_guiding.glsl"
                COMMENT "Compiling surfel_ray.comp (${variant})"
                VERBATIM
            )
            list(APPEND model_shader_headers "${cache_header}")
        endforeach()
    endif()
    # 正常画面和 B 视图共用反弹光。没有可用 GI 时，延迟光照管线无需绑定反弹光图。
    if(shader_name STREQUAL "surfel_ray.comp" OR shader_name STREQUAL "surfel_generate.comp"
       OR shader_name STREQUAL "lighting.frag")
        set(bounce_header "${shader_dir}/${shader_name}.bounce.inc")
        add_custom_command(
            OUTPUT "${bounce_header}"
            COMMAND "${CMAKE_COMMAND}" -E make_directory "${shader_dir}"
            COMMAND Vulkan::glslc --target-env=vulkan1.3 ${spirv_options} -DDD_SURFEL_BOUNCE=1
                    -mfmt=num -o "${bounce_header}" "${shader}"
            DEPENDS Vulkan::glslc "${shader}" ${model_shader_includes} ${extra_includes}
                    "${PROJECT_SOURCE_DIR}/shaders/surfel_bounce.glsl"
            COMMENT "Compiling ${shader_name} (diffuse bounce)"
            VERBATIM
        )
        list(APPEND model_shader_headers "${bounce_header}")
    endif()
endforeach()

set(renderer_sources
    src/model/model.cpp
    src/model/model_data.cpp
    src/model/gltf_model_data.cpp
    src/model/model_texture.cpp
    src/camera/model_camera.cpp
    src/camera/camera_gpu_resources.h
    src/camera/camera_gpu_resources.cpp
    src/passes/draw_scene_models.h
    src/passes/draw_scene_models.cpp
    src/passes/directional_light_constants.h
    src/passes/shadow_pass.h
    src/passes/shadow_pass.cpp
    src/passes/geometry_pass.h
    src/passes/geometry_pass.cpp
    src/passes/lighting_pass.h
    src/passes/lighting_pass.cpp
    src/passes/transparent_pass.h
    src/passes/transparent_pass.cpp
    src/passes/taa_pass.h
    src/passes/taa_pass.cpp
    src/gi/surfel_pool.cpp
    src/gi/surfel_gi.cpp
    src/gi/surfel_compute_bindings.h
    src/gi/surfel_compute_bindings.cpp
    src/gi/surfel_update_pass.h
    src/gi/surfel_update_pass.cpp
    src/gi/surfel_generation_pass.h
    src/gi/surfel_generation_pass.cpp
    src/gi/surfel_acceleration_structure.h
    src/gi/surfel_acceleration_structure.cpp
    src/gi/surfel_ray_pass.h
    src/gi/surfel_ray_pass.cpp
    src/gi/surfel_integrate_pass.h
    src/gi/surfel_integrate_pass.cpp
    src/gi/surfel_visualization_pass.h
    src/gi/surfel_visualization_pass.cpp
    src/gi/surfel_grid_build_pass.h
    src/gi/surfel_grid_build_pass.cpp
)
source_group(TREE "${CMAKE_CURRENT_SOURCE_DIR}/src" FILES ${renderer_sources})

set(model_public_headers
    include/dd/renderer/model.h
    include/dd/renderer/model_data.h
    include/dd/renderer/model_texture.h
)
set(camera_public_headers include/dd/renderer/model_camera.h)
set(gi_public_headers
    include/dd/renderer/gi/surfel_pool.h
    include/dd/renderer/gi/surfel_gi.h
)
set(scene_files
    include/dd/renderer/frame_bindings.h
    include/dd/renderer/scene_ray_tracing.h
    include/dd/renderer/scene.h
    include/dd/renderer/scene_renderer.h
    include/dd/renderer/directional_light.h
    include/dd/renderer/local_light.h
    src/light_gpu_resources.h
    src/light_gpu_resources.cpp
    src/scene.cpp
    src/scene_renderer.cpp
    src/environment_map.h
    src/environment_map.cpp
    src/directional_light.cpp
)
source_group("model" FILES ${model_public_headers})
source_group("camera" FILES ${camera_public_headers})
source_group("gi" FILES ${gi_public_headers})
source_group("" FILES ${scene_files})

add_library(dd_renderer STATIC
    ${model_public_headers}
    ${camera_public_headers}
    ${gi_public_headers}
    ${scene_files}
    ${renderer_sources}
    ${model_shaders}
    ${model_shader_includes}
    ${surfel_grid_includes}
    "${PROJECT_SOURCE_DIR}/shaders/environment.glsl"
    "${PROJECT_SOURCE_DIR}/shaders/local_lights.glsl"
    "${PROJECT_SOURCE_DIR}/shaders/surfel.glsl"
    "${PROJECT_SOURCE_DIR}/shaders/surfel_spawn.glsl"
    "${PROJECT_SOURCE_DIR}/shaders/surfel_bounce.glsl"
    "${PROJECT_SOURCE_DIR}/shaders/surfel_emitter.glsl"
    "${PROJECT_SOURCE_DIR}/shaders/surfel_bounce_cache.glsl"
    "${PROJECT_SOURCE_DIR}/shaders/surfel_guiding.glsl"
    "${PROJECT_SOURCE_DIR}/shaders/surfel_depth.glsl"
    "${PROJECT_SOURCE_DIR}/shaders/surfel_ray_budget.h"
    "${PROJECT_SOURCE_DIR}/shaders/surfel_msme.glsl"
    "${PROJECT_SOURCE_DIR}/shaders/surfel_upsample.glsl"
    ${model_shader_headers}
)
add_library(dd::renderer ALIAS dd_renderer)

target_include_directories(dd_renderer PUBLIC include PRIVATE src
    "${PROJECT_SOURCE_DIR}/shaders" "${CMAKE_CURRENT_BINARY_DIR}/shaders/$<CONFIG>")
target_include_directories(dd_renderer SYSTEM PRIVATE "${PROJECT_SOURCE_DIR}/third_party/stb" "${PROJECT_SOURCE_DIR}/third_party/tinyobjloader" "${PROJECT_SOURCE_DIR}/third_party/cgltf")
target_link_libraries(dd_renderer PUBLIC dd::vulkan glm::glm-header-only)
