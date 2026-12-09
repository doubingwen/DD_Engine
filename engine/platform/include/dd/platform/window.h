#pragma once

#include <windows.h>

#include <array>
#include <cstdint>

namespace dd_platform {

/// 保存窗口客户区的宽度和高度，供渲染器确定绘制区域。
struct WindowSize {
    std::uint32_t width = 0;
    std::uint32_t height = 0;
};

/// 管理 Win32 窗口，处理窗口消息并提供原生窗口句柄和客户区尺寸。
class Window {
public:
    explicit Window(const wchar_t* title, WindowSize initialClientSize = {960, 540});
    ~Window();

    Window(const Window&) = delete;
    Window& operator=(const Window&) = delete;

    [[nodiscard]] HWND handle() const noexcept;
    [[nodiscard]] HINSTANCE module() const noexcept;
    [[nodiscard]] WindowSize clientSize() const;
    [[nodiscard]] bool keyDown(unsigned char virtualKey) const noexcept;
    [[nodiscard]] POINT takeMouseLookDelta() noexcept;
    [[nodiscard]] bool pollEvents() const;
    void setTitle(const wchar_t* title) const;
    void show() const;
    void waitForEvents() const;

private:
    static LRESULT CALLBACK windowProcedure(HWND window, UINT message, WPARAM wParam, LPARAM lParam);
    mutable std::array<bool, 256> keys_{};
    mutable bool mouseLooking_ = false;
    mutable POINT lastMouse_{};
    mutable POINT mouseLookDelta_{};
    HINSTANCE module_ = nullptr;
    HWND window_ = nullptr;
};

} // namespace dd_platform
