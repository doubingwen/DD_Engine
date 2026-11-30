add_library(dd_platform STATIC
    include/dd/platform/window.h
    src/window_win32.cpp
)
add_library(dd::platform ALIAS dd_platform)

target_compile_features(dd_platform PUBLIC cxx_std_20)
target_include_directories(dd_platform PUBLIC include)
target_compile_definitions(dd_platform PUBLIC WIN32_LEAN_AND_MEAN NOMINMAX PRIVATE UNICODE)
target_link_libraries(dd_platform PRIVATE user32)
