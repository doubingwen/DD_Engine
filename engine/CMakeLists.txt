find_package(Vulkan 1.3 REQUIRED COMPONENTS glslc)

add_subdirectory(vulkan)
add_subdirectory(renderer)

if(WIN32)
    add_subdirectory(platform)
endif()
