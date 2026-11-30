add_executable(dd_sandbox src/main.cpp)
target_link_libraries(dd_sandbox PRIVATE dd::vulkan)

if(WIN32)
    target_link_libraries(dd_sandbox PRIVATE dd::platform dd::renderer)
endif()
