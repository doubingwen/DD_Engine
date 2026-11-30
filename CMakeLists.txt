cmake_minimum_required(VERSION 3.24)

project(DD_Engine LANGUAGES CXX)

set(CMAKE_CXX_EXTENSIONS OFF)

if(MSVC)
    add_compile_options(/source-charset:utf-8)
endif()

add_subdirectory(engine)
add_subdirectory(apps/sandbox)

set_property(DIRECTORY PROPERTY VS_STARTUP_PROJECT dd_sandbox)
