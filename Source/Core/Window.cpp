// Window.cpp: Win32 window creation, layout (mode/monitor/size) and message handling.

#include "Window.h"

#include "Win32.h"

#include <shellscalingapi.h>
#include <windowsx.h>

#include "Logger.h"
#include "StringUtils.h"

#include <algorithm>

#if defined(_MSC_VER)
#pragma comment(lib, "shcore.lib")
#endif

namespace Gfx
{
    // Lets the window procedure bind the HWND before CreateWindowExW returns.
    struct WindowProcAccess
    {
        static void Attach(Window& window, HWND hwnd) noexcept { window.m_hwnd = hwnd; }
    };

    namespace
    {
        constexpr const wchar_t* kWindowClassName = L"GfxWindowClass";
        constexpr WPARAM kDbtDevNodesChanged = 0x0007; // DBT_DEVNODES_CHANGED (<dbt.h>)

        bool IsFullscreen(WindowMode mode) noexcept
        {
            return mode == WindowMode::BorderlessFullscreen || mode == WindowMode::ExclusiveFullscreen;
        }

        DWORD StyleFor(WindowMode mode) noexcept
        {
            switch (mode)
            {
            case WindowMode::Windowed:      return WS_OVERLAPPEDWINDOW;
            case WindowMode::WindowedFixed: return WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX;
            case WindowMode::BorderlessFullscreen:
            case WindowMode::ExclusiveFullscreen:
                break;
            }
            return WS_POPUP;
        }

        DWORD ExStyleFor(WindowMode mode) noexcept
        {
            return IsFullscreen(mode) ? DWORD(WS_EX_APPWINDOW) : DWORD(0);
        }

        BYTE ToByte(float v) noexcept
        {
            return static_cast<BYTE>(std::clamp(v, 0.0f, 1.0f) * 255.0f + 0.5f);
        }

        HBRUSH CreateBackgroundBrush(const Color& c) noexcept
        {
            return CreateSolidBrush(RGB(ToByte(c.r), ToByte(c.g), ToByte(c.b)));
        }

        // Outer window rectangle (desktop coordinates) for a layout.
        RECT ComputeBounds(const WindowDesc& desc, const MonitorInfo& monitor, DWORD style, DWORD exStyle) noexcept
        {
            if (IsFullscreen(desc.Mode))
            {
                const IntRect& b = monitor.Bounds;
                if (desc.UseNativeResolution)
                    return { b.Left, b.Top, b.Right, b.Bottom };
                const int w = std::clamp(desc.Width, 1, std::max(b.Width(), 1));
                const int h = std::clamp(desc.Height, 1, std::max(b.Height(), 1));
                const int x = b.Left + (b.Width() - w) / 2;
                const int y = b.Top + (b.Height() - h) / 2;
                return { x, y, x + w, y + h };
            }

            RECT rc{ 0, 0, std::max(desc.Width, 1), std::max(desc.Height, 1) };
            if (!AdjustWindowRectExForDpi(&rc, style, FALSE, exStyle, monitor.Dpi))
                AdjustWindowRectEx(&rc, style, FALSE, exStyle);

            const IntRect& wa = monitor.WorkArea;
            const int waW = std::max(wa.Width(), 1);
            const int waH = std::max(wa.Height(), 1);
            const int w = std::min(static_cast<int>(rc.right - rc.left), waW);
            const int h = std::min(static_cast<int>(rc.bottom - rc.top), waH);
            const int x = std::clamp(wa.Left + desc.PositionX, wa.Left, wa.Left + waW - w);
            const int y = std::clamp(wa.Top + desc.PositionY, wa.Top, wa.Top + waH - h);
            return { x, y, x + w, y + h };
        }

        LRESULT CALLBACK WindowProc(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam)
        {
            if (message == WM_NCCREATE)
            {
                const auto* cs = reinterpret_cast<const CREATESTRUCTW*>(lParam);
                auto* self = static_cast<Window*>(cs->lpCreateParams);
                if (self)
                {
                    SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
                    WindowProcAccess::Attach(*self, hwnd);
                }
            }

            auto* self = reinterpret_cast<Window*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
            if (!self)
                return DefWindowProcW(hwnd, message, wParam, lParam);
            return static_cast<LRESULT>(self->HandleMessage(static_cast<std::uint32_t>(message),
                                                            static_cast<std::uintptr_t>(wParam),
                                                            static_cast<std::intptr_t>(lParam)));
        }

        bool RegisterWindowClass(HINSTANCE instance)
        {
            static bool registered = false;
            if (registered)
                return true;

            WNDCLASSEXW wc{};
            wc.cbSize = sizeof(wc);
            wc.style = CS_HREDRAW | CS_VREDRAW | CS_DBLCLKS;
            wc.lpfnWndProc = &WindowProc;
            wc.hInstance = instance;
            wc.hIcon = LoadIconW(nullptr, IDI_APPLICATION);
            wc.hIconSm = wc.hIcon;
            wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
            wc.hbrBackground = nullptr; // painted in WM_ERASEBKGND with the configured color
            wc.lpszClassName = kWindowClassName;
            if (!RegisterClassExW(&wc) && GetLastError() != ERROR_CLASS_ALREADY_EXISTS)
            {
                LOG_ERROR("RegisterClassExW failed (error {})", static_cast<unsigned long>(GetLastError()));
                return false;
            }
            registered = true;
            return true;
        }
    }

    Window::~Window()
    {
        DestroyWindow();
    }

    bool Window::CreateWindow(const WindowDesc& desc, const MonitorInfo& monitor)
    {
        if (m_hwnd)
        {
            LOG_WARNING("Window::CreateWindow called on an existing window; applying the layout instead");
            ApplyLayout(desc, monitor);
            return true;
        }

        HINSTANCE instance = GetModuleHandleW(nullptr);
        if (!RegisterWindowClass(instance))
            return false;

        m_desc = desc;
        m_monitor = monitor;
        m_dpi = monitor.Dpi;
        m_minimized = false;
        m_focused = false;
        m_layoutPending = false;
        m_highSurrogate = 0;

        if (m_backgroundBrush)
            DeleteObject(static_cast<HBRUSH>(m_backgroundBrush));
        m_backgroundBrush = CreateBackgroundBrush(m_desc.Background);

        const DWORD style = StyleFor(m_desc.Mode);
        const DWORD exStyle = ExStyleFor(m_desc.Mode);
        const RECT r = ComputeBounds(m_desc, m_monitor, style, exStyle);
        const std::wstring title = Utf8ToWide(m_desc.Title);

        m_applyingLayout = true;
        HWND hwnd = CreateWindowExW(exStyle, kWindowClassName, title.c_str(), style, r.left, r.top, r.right - r.left,
                                    r.bottom - r.top, nullptr, nullptr, instance, this);
        m_applyingLayout = false;
        if (!hwnd)
        {
            LOG_ERROR("CreateWindowExW failed (error {})", static_cast<unsigned long>(GetLastError()));
            m_hwnd = nullptr;
            DeleteObject(static_cast<HBRUSH>(m_backgroundBrush));
            m_backgroundBrush = nullptr;
            return false;
        }
        m_hwnd = hwnd;

        ApplyStyleAndBounds();
        UpdateClientSize();
        m_running = true;

        LOG_INFO("Window created: {} {}x{} on monitor {} '{}' (dpi {})", ToString(m_desc.Mode), m_clientWidth,
                 m_clientHeight, m_monitor.Index, m_monitor.Name, m_dpi);
        return true;
    }

    void Window::DestroyWindow()
    {
        if (m_hwnd)
            ::DestroyWindow(m_hwnd); // WM_NCDESTROY clears m_hwnd
        m_hwnd = nullptr;
        if (m_backgroundBrush)
        {
            DeleteObject(static_cast<HBRUSH>(m_backgroundBrush));
            m_backgroundBrush = nullptr;
        }
        m_clientWidth = m_clientHeight = 0;
        m_running = false;
        m_minimized = false;
        m_focused = false;
        m_applyingLayout = false;
        m_layoutPending = false;
        m_highSurrogate = 0;
    }

    void Window::Show()
    {
        if (!m_hwnd)
            return;
        ShowWindow(m_hwnd, SW_SHOW);
        SetForegroundWindow(m_hwnd);
        SetFocus(m_hwnd);
    }

    void Window::Hide()
    {
        if (m_hwnd)
            ShowWindow(m_hwnd, SW_HIDE);
    }

    void Window::Resize(int clientWidth, int clientHeight)
    {
        m_desc.Width = std::max(clientWidth, 1);
        m_desc.Height = std::max(clientHeight, 1);
        ApplyStyleAndBounds();
    }

    void Window::SetPosition(int x, int y)
    {
        m_desc.PositionX = x - m_monitor.WorkArea.Left;
        m_desc.PositionY = y - m_monitor.WorkArea.Top;
        ApplyStyleAndBounds();
    }

    void Window::SetMonitor(const MonitorInfo& monitor)
    {
        m_monitor = monitor;
        ApplyStyleAndBounds();
    }

    void Window::SetWindowMode(WindowMode mode)
    {
        m_desc.Mode = mode;
        ApplyStyleAndBounds();
    }

    void Window::ApplyLayout(const WindowDesc& desc, const MonitorInfo& monitor)
    {
        const bool titleChanged = desc.Title != m_desc.Title;
        const bool backgroundChanged = desc.Background != m_desc.Background;
        m_desc = desc;
        m_monitor = monitor;
        if (titleChanged)
            SetTitle(m_desc.Title);
        if (backgroundChanged)
            SetBackgroundColor(m_desc.Background);
        ApplyStyleAndBounds();
    }

    void Window::SetBackgroundColor(const Color& color)
    {
        m_desc.Background = color;
        HBRUSH brush = CreateBackgroundBrush(color);
        if (!brush)
        {
            LOG_WARNING("CreateSolidBrush failed; keeping the previous background brush");
            return;
        }
        if (m_backgroundBrush)
            DeleteObject(static_cast<HBRUSH>(m_backgroundBrush));
        m_backgroundBrush = brush;
        if (m_hwnd)
            InvalidateRect(m_hwnd, nullptr, TRUE);
    }

    void Window::SetTitle(std::string_view title)
    {
        m_desc.Title = std::string(title);
        if (m_hwnd)
            SetWindowTextW(m_hwnd, Utf8ToWide(title).c_str());
    }

    WindowPosition Window::GetPosition() const noexcept
    {
        RECT r{};
        if (m_hwnd && GetWindowRect(m_hwnd, &r))
            return { static_cast<int>(r.left), static_cast<int>(r.top) };
        return { m_monitor.WorkArea.Left + m_desc.PositionX, m_monitor.WorkArea.Top + m_desc.PositionY };
    }

    bool Window::ProcessMessages()
    {
        MSG msg{};
        while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE))
        {
            if (msg.message == WM_QUIT)
            {
                m_running = false;
                continue;
            }
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
        return m_running;
    }

    void Window::WaitForMessages()
    {
        WaitMessage();
    }

    void Window::ApplyStyleAndBounds()
    {
        if (!m_hwnd)
            return;

        const bool fullscreen = IsFullscreen(m_desc.Mode);
        const LONG_PTR currentStyle = GetWindowLongPtrW(m_hwnd, GWL_STYLE);
        const DWORD style = StyleFor(m_desc.Mode) | (static_cast<DWORD>(currentStyle) & WS_VISIBLE);
        const DWORD exStyle = ExStyleFor(m_desc.Mode);

        const int oldWidth = m_clientWidth;
        const int oldHeight = m_clientHeight;

        m_applyingLayout = true;
        SetWindowLongPtrW(m_hwnd, GWL_STYLE, static_cast<LONG_PTR>(style));
        SetWindowLongPtrW(m_hwnd, GWL_EXSTYLE, static_cast<LONG_PTR>(exStyle));

        if (IsIconic(m_hwnd))
        {
            // Moving a minimized window only moves its icon; finish on restore.
            SetWindowPos(m_hwnd, nullptr, 0, 0, 0, 0,
                         SWP_FRAMECHANGED | SWP_NOACTIVATE | SWP_NOZORDER | SWP_NOMOVE | SWP_NOSIZE);
            m_applyingLayout = false;
            m_layoutPending = true;
            return;
        }
        if (IsZoomed(m_hwnd))
            ShowWindow(m_hwnd, SW_SHOWNOACTIVATE); // leave the maximized state so the explicit rect applies

        const RECT r = ComputeBounds(m_desc, m_monitor, style, exStyle);
        UINT flags = SWP_FRAMECHANGED | SWP_NOACTIVATE;
        HWND insertAfter = HWND_TOP;
        if (!fullscreen)
        {
            flags |= SWP_NOZORDER;
            insertAfter = nullptr;
        }
        SetWindowPos(m_hwnd, insertAfter, r.left, r.top, r.right - r.left, r.bottom - r.top, flags);
        m_applyingLayout = false;
        m_layoutPending = false;

        if (const UINT dpi = GetDpiForWindow(m_hwnd); dpi != 0)
            m_dpi = dpi;
        UpdateClientSize();

        if ((m_clientWidth != oldWidth || m_clientHeight != oldHeight) && m_clientWidth > 0 && m_clientHeight > 0 &&
            m_events.OnResize)
        {
            m_events.OnResize(static_cast<std::uint32_t>(m_clientWidth), static_cast<std::uint32_t>(m_clientHeight));
        }
    }

    void Window::UpdateClientSize()
    {
        RECT rc{};
        if (m_hwnd && GetClientRect(m_hwnd, &rc))
        {
            m_clientWidth = static_cast<int>(rc.right - rc.left);
            m_clientHeight = static_cast<int>(rc.bottom - rc.top);
        }
    }

    std::intptr_t Window::HandleMessage(std::uint32_t message, std::uintptr_t wParamIn, std::intptr_t lParamIn)
    {
        HWND hwnd = m_hwnd;
        const auto wParam = static_cast<WPARAM>(wParamIn);
        const auto lParam = static_cast<LPARAM>(lParamIn);

        switch (message)
        {
        case WM_SIZE:
        {
            if (wParam == SIZE_MINIMIZED)
            {
                if (!m_minimized)
                {
                    m_minimized = true;
                    if (m_events.OnMinimize) m_events.OnMinimize(true);
                }
                return 0;
            }

            const bool wasMinimized = m_minimized;
            m_minimized = false;
            if (wasMinimized && m_events.OnMinimize)
                m_events.OnMinimize(false);

            const int oldWidth = m_clientWidth;
            const int oldHeight = m_clientHeight;
            m_clientWidth = static_cast<int>(LOWORD(lParam));
            m_clientHeight = static_cast<int>(HIWORD(lParam));

            if (!m_applyingLayout)
            {
                if (m_layoutPending)
                {
                    ApplyStyleAndBounds(); // fires OnResize itself if the size changed
                }
                else if (m_clientWidth > 0 && m_clientHeight > 0 &&
                         (wasMinimized || m_clientWidth != oldWidth || m_clientHeight != oldHeight) && m_events.OnResize)
                {
                    m_events.OnResize(static_cast<std::uint32_t>(m_clientWidth), static_cast<std::uint32_t>(m_clientHeight));
                }
            }
            return 0;
        }

        case WM_DPICHANGED:
        {
            m_dpi = HIWORD(wParam);
            if (!IsFullscreen(m_desc.Mode) && !m_applyingLayout)
            {
                // During ApplyStyleAndBounds the rect was already computed for the target DPI.
                const auto* suggested = reinterpret_cast<const RECT*>(lParam);
                SetWindowPos(hwnd, nullptr, suggested->left, suggested->top, suggested->right - suggested->left,
                             suggested->bottom - suggested->top, SWP_NOZORDER | SWP_NOACTIVATE);
            }
            if (m_events.OnDpiChanged)
                m_events.OnDpiChanged(m_dpi, static_cast<float>(m_dpi) / 96.0f);
            return 0;
        }

        case WM_DISPLAYCHANGE:
            if (m_events.OnDisplayChange) m_events.OnDisplayChange();
            return 0;

        case WM_DEVICECHANGE:
            if (wParam == kDbtDevNodesChanged && m_events.OnDisplayChange)
                m_events.OnDisplayChange();
            break;

        case WM_ERASEBKGND:
        {
            if (!m_backgroundBrush)
                break;
            RECT rc{};
            GetClientRect(hwnd, &rc);
            FillRect(reinterpret_cast<HDC>(wParam), &rc, static_cast<HBRUSH>(m_backgroundBrush));
            return 1;
        }

        case WM_PAINT:
        {
            PAINTSTRUCT ps{};
            if (HDC hdc = BeginPaint(hwnd, &ps))
            {
                if (m_backgroundBrush)
                    FillRect(hdc, &ps.rcPaint, static_cast<HBRUSH>(m_backgroundBrush));
                EndPaint(hwnd, &ps);
            }
            return 0;
        }

        case WM_ACTIVATEAPP:
            m_focused = wParam != 0;
            if (m_events.OnActivate) m_events.OnActivate(m_focused);
            return 0;

        case WM_KEYDOWN:
        case WM_SYSKEYDOWN:
        case WM_KEYUP:
        case WM_SYSKEYUP:
        {
            const bool down = message == WM_KEYDOWN || message == WM_SYSKEYDOWN;
            const bool repeat = down && (lParam & (LPARAM(1) << 30)) != 0;
            const auto vk = static_cast<std::uint32_t>(wParam);
            if (m_events.OnKey)
                m_events.OnKey(vk, down, repeat);
            if (message == WM_SYSKEYDOWN && vk == VK_F4)
                break; // Alt+F4 -> DefWindowProcW -> WM_CLOSE
            return 0;
        }

        case WM_CHAR:
        {
            const auto unit = static_cast<char16_t>(wParam);
            if (unit >= 0xD800 && unit <= 0xDBFF)
            {
                m_highSurrogate = unit;
                return 0;
            }
            char32_t codepoint = unit;
            if (unit >= 0xDC00 && unit <= 0xDFFF)
            {
                if (m_highSurrogate == 0)
                    return 0; // unpaired low surrogate
                codepoint = 0x10000 + ((char32_t(m_highSurrogate) - 0xD800) << 10) + (char32_t(unit) - 0xDC00);
            }
            m_highSurrogate = 0;
            if (m_events.OnChar)
                m_events.OnChar(codepoint);
            return 0;
        }

        case WM_MOUSEMOVE:
            if (m_events.OnMouseMove)
                m_events.OnMouseMove(GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam));
            return 0;

        case WM_LBUTTONDOWN: case WM_LBUTTONDBLCLK:
        case WM_RBUTTONDOWN: case WM_RBUTTONDBLCLK:
        case WM_MBUTTONDOWN: case WM_MBUTTONDBLCLK:
        {
            const int button = (message == WM_LBUTTONDOWN || message == WM_LBUTTONDBLCLK) ? 0
                             : (message == WM_RBUTTONDOWN || message == WM_RBUTTONDBLCLK) ? 1 : 2;
            SetCapture(hwnd);
            if (m_events.OnMouseButton)
                m_events.OnMouseButton(button, true);
            return 0;
        }

        case WM_LBUTTONUP:
        case WM_RBUTTONUP:
        case WM_MBUTTONUP:
        {
            const int button = message == WM_LBUTTONUP ? 0 : message == WM_RBUTTONUP ? 1 : 2;
            if ((wParam & (MK_LBUTTON | MK_RBUTTON | MK_MBUTTON)) == 0)
                ReleaseCapture(); // only when no other button is still held
            if (m_events.OnMouseButton)
                m_events.OnMouseButton(button, false);
            return 0;
        }

        case WM_MOUSEWHEEL:
            if (m_events.OnMouseWheel)
                m_events.OnMouseWheel(static_cast<float>(GET_WHEEL_DELTA_WPARAM(wParam)) / static_cast<float>(WHEEL_DELTA));
            return 0;

        case WM_SYSCOMMAND:
            if ((wParam & 0xFFF0) == SC_KEYMENU)
                return 0; // no Alt menu activation / beep
            break;

        case WM_MENUCHAR:
            return MAKELRESULT(0, MNC_CLOSE);

        case WM_CLOSE:
            if (m_events.OnCloseRequested && !m_events.OnCloseRequested())
                return 0;
            ::DestroyWindow(hwnd);
            return 0;

        case WM_DESTROY:
            m_running = false;
            PostQuitMessage(0);
            return 0;

        case WM_NCDESTROY:
        {
            SetWindowLongPtrW(hwnd, GWLP_USERDATA, 0);
            const LRESULT result = DefWindowProcW(hwnd, message, wParam, lParam);
            m_hwnd = nullptr;
            return static_cast<std::intptr_t>(result);
        }

        default:
            break;
        }
        return static_cast<std::intptr_t>(DefWindowProcW(hwnd, message, wParam, lParam));
    }

    void EnableDpiAwareness() noexcept
    {
        if (HMODULE user32 = GetModuleHandleW(L"user32.dll"))
        {
            using SetContextFn = BOOL(WINAPI*)(DPI_AWARENESS_CONTEXT);
            const FARPROC proc = GetProcAddress(user32, "SetProcessDpiAwarenessContext");
            if (proc)
            {
                const auto setContext = reinterpret_cast<SetContextFn>(reinterpret_cast<void*>(proc));
                // Fails with ERROR_ACCESS_DENIED when the manifest already set it: fine.
                if (setContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2) || GetLastError() == ERROR_ACCESS_DENIED)
                    return;
            }
        }
        // Windows 10 before 1703: per-monitor v1. E_ACCESSDENIED means already set.
        const HRESULT hr = SetProcessDpiAwareness(PROCESS_PER_MONITOR_DPI_AWARE);
        (void)hr;
    }
}
