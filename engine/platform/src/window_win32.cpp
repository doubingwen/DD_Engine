#include "dd/platform/window.h"

#include <system_error>

namespace dd_platform {
namespace {

[[noreturn]] void throwLastError(const char* operation) {
    throw std::system_error(static_cast<int>(GetLastError()), std::system_category(), operation);
}

LRESULT CALLBACK windowProcedure(HWND window, UINT message, WPARAM wParam, LPARAM lParam) {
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

ATOM registerWindowClass(HINSTANCE module) {
    static const ATOM windowClass = [module] {
        const WNDCLASSW classInfo{
            .lpfnWndProc = windowProcedure,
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

Window::Window(const wchar_t* title) : module_(GetModuleHandleW(nullptr)) {
    if (!module_) {
        throwLastError("GetModuleHandleW");
    }

    const ATOM windowClass = registerWindowClass(module_);
    window_ = CreateWindowExW(
        0, MAKEINTATOM(windowClass), title, WS_OVERLAPPEDWINDOW,
        CW_USEDEFAULT, CW_USEDEFAULT, 960, 540, nullptr, nullptr, module_, nullptr);
    if (!window_) {
        throwLastError("CreateWindowExW");
    }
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

void Window::show() const {
    ShowWindow(window_, SW_SHOW);
}

void Window::waitForEvents() const {
    if (!WaitMessage()) {
        throwLastError("WaitMessage");
    }
}

} // namespace dd_platform
