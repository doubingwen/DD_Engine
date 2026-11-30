find_package(Vulkan 1.3 REQUIRED)

add_library(dd_vulkan STATIC
    include/dd/vulkan/clear_renderer.h
    include/dd/vulkan/device.h
    include/dd/vulkan/instance.h
    include/dd/vulkan/loader.h
    include/dd/vulkan/physical_device.h
    include/dd/vulkan/swapchain.h
    src/clear_renderer.cpp
    src/device.cpp
    src/instance.cpp
    src/loader.cpp
    src/physical_device.cpp
    src/swapchain.cpp
    src/vulkan_query.h
)
add_library(dd::vulkan ALIAS dd_vulkan)

target_compile_features(dd_vulkan PUBLIC cxx_std_20)
target_include_directories(dd_vulkan PUBLIC include)
target_link_libraries(dd_vulkan PUBLIC Vulkan::Vulkan)

if(WIN32)
    target_sources(dd_vulkan PRIVATE
        include/dd/vulkan/win32_surface.h
        src/win32_surface.cpp
    )
    target_compile_definitions(dd_vulkan PRIVATE WIN32_LEAN_AND_MEAN NOMINMAX)
endif()
