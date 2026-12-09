#include "dd/platform/window.h"

#include <windowsx.h>
#include <system_error>
#include <utility>

namespace dd_platform {
namespace {

[[noreturn]] void throwLastError(const char* operation) {
    throw std::system_error(static_cast<int>(GetLastError()), std::system_category(), operation);
}

} // namespace

LRESULT CALLBACK Window::windowProcedure(HWND window, UINT message, WPARAM wParam, LPARAM lParam) {
    if (message == WM_NCCREATE) {
        const auto* creation = reinterpret_cast<const CREATESTRUCTW*>(lParam);
        SetWindowLongPtrW(window, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(creation->lpCreateParams));
    }
    auto* self = reinterpret_cast<Window*>(GetWindowLongPtrW(window, GWLP_USERDATA));
    if (self) {
        if (message == WM_DPICHANGED) {
            const auto& area = *reinterpret_cast<const RECT*>(lParam);
            SetWindowPos(window, nullptr, area.left, area.top, area.right - area.left, area.bottom - area.top,
                         SWP_NOZORDER | SWP_NOACTIVATE);
            return 0;
        }
        if (message == WM_RBUTTONDOWN) {
            SetCapture(window);
            self->mouseLooking_ = GetCapture() == window;
            self->lastMouse_ = {GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)};
            return 0;
        }
        if (message == WM_MOUSEMOVE && self->mouseLooking_) {
            const POINT current{GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)};
            self->mouseLookDelta_.x += current.x - self->lastMouse_.x;
            self->mouseLookDelta_.y += current.y - self->lastMouse_.y;
            self->lastMouse_ = current;
            return 0;
        }
        if (message == WM_RBUTTONUP || message == WM_CANCELMODE || message == WM_CAPTURECHANGED) {
            self->mouseLooking_ = false;
            if (message != WM_CAPTURECHANGED && GetCapture() == window) ReleaseCapture();
        }
        if ((message == WM_KEYDOWN || message == WM_KEYUP) && wParam < self->keys_.size()) {
            self->keys_[wParam] = message == WM_KEYDOWN;
        }
        if (message == WM_KILLFOCUS || (message == WM_SIZE && wParam == SIZE_MINIMIZED)) {
            self->keys_.fill(false);
            self->mouseLooking_ = false;
            self->mouseLookDelta_ = {};
            if (GetCapture() == window) ReleaseCapture();
        }
    }
    if (message == WM_CLOSE) {
        // The window stays alive until the application releases its Vulkan surface.
        PostQuitMessage(0);
        return 0;
    }
    if (message == WM_ERASEBKGND) {
        // Vulkan paints the client area.
        return 1;
    }
    return DefWindowProcW(window, message, wParam, lParam);
}

namespace {

ATOM registerWindowClass(HINSTANCE module, WNDPROC procedure) {
    static const ATOM windowClass = [module, procedure] {
        const WNDCLASSW classInfo{
            .lpfnWndProc = procedure,
            .hInstance = module,
            .hCursor = LoadCursorW(nullptr, IDC_ARROW),
            .lpszClassName = L"DD_EngineWindow",
        };
        const ATOM registeredClass = RegisterClassW(&classInfo);
        if (registeredClass == 0) {
            throwLastError("RegisterClassW");
        }
        return registeredClass;
    }();
    return windowClass;
}

} // namespace

Window::Window(const wchar_t* title, WindowSize initialClientSize) : module_(GetModuleHandleW(nullptr)) {
    if (!module_) {
        throwLastError("GetModuleHandleW");
    }

    const ATOM windowClass = registerWindowClass(module_, windowProcedure);
    constexpr DWORD style = WS_OVERLAPPEDWINDOW;
    HWND window = CreateWindowExW(
        0, MAKEINTATOM(windowClass), title, style,
        CW_USEDEFAULT, CW_USEDEFAULT, CW_USEDEFAULT, CW_USEDEFAULT, nullptr, nullptr, module_, this);
    if (!window) {
        throwLastError("CreateWindowExW");
    }
    // Use the DPI of the monitor Windows chose for this window.
    RECT bounds{0, 0, static_cast<LONG>(initialClientSize.width), static_cast<LONG>(initialClientSize.height)};
    if (!AdjustWindowRectExForDpi(&bounds, style, FALSE, 0, GetDpiForWindow(window)) ||
        !SetWindowPos(window, nullptr, 0, 0, bounds.right - bounds.left, bounds.bottom - bounds.top,
                      SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE)) {
        const DWORD error = GetLastError();
        DestroyWindow(window);
        throw std::system_error(static_cast<int>(error), std::system_category(), "Set initial window size");
    }
    window_ = window;
}

Window::~Window() {
    DestroyWindow(window_);
}

HWND Window::handle() const noexcept {
    return window_;
}

HINSTANCE Window::module() const noexcept {
    return module_;
}

WindowSize Window::clientSize() const {
    if (IsIconic(window_)) {
        return {};
    }

    RECT area{};
    if (!GetClientRect(window_, &area)) {
        throwLastError("GetClientRect");
    }
    return {static_cast<std::uint32_t>(area.right - area.left),
            static_cast<std::uint32_t>(area.bottom - area.top)};
}

bool Window::keyDown(unsigned char virtualKey) const noexcept {
    return keys_[virtualKey];
}

POINT Window::takeMouseLookDelta() noexcept {
    return std::exchange(mouseLookDelta_, POINT{});
}

bool Window::pollEvents() const {
    MSG message{};
    while (PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE)) {
        if (message.message == WM_QUIT) {
            return false;
        }
        TranslateMessage(&message);
        DispatchMessageW(&message);
    }
    return true;
}

void Window::setTitle(const wchar_t* title) const {
    if (!SetWindowTextW(window_, title)) {
        throwLastError("SetWindowTextW");
    }
}

void Window::show() const {
    ShowWindow(window_, SW_SHOW);
}

void Window::waitForEvents() const {
    if (!WaitMessage()) {
        throwLastError("WaitMessage");
    }
}

} // namespace dd_platform
