#pragma once

#include <windows.h>

#include <cstdint>

namespace dd_platform {

struct WindowSize {
    std::uint32_t width = 0;
    std::uint32_t height = 0;
};

class Window {
public:
    explicit Window(const wchar_t* title);
    ~Window();

    Window(const Window&) = delete;
    Window& operator=(const Window&) = delete;

    [[nodiscard]] HWND handle() const noexcept;
    [[nodiscard]] HINSTANCE module() const noexcept;
    [[nodiscard]] WindowSize clientSize() const;
    [[nodiscard]] bool pollEvents() const;
    void show() const;
    void waitForEvents() const;

private:
    HINSTANCE module_ = nullptr;
    HWND window_ = nullptr;
};

} // namespace dd_platform
