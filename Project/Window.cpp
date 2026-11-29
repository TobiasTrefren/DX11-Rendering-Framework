#include "Window.h"

#include <shellscalingapi.h>

#include <algorithm>


namespace
{
    constexpr wchar_t kClassName[] = L"NullfaceRendererWindow";
    constexpr DWORD kFullscreenStyle = WS_POPUP;
    constexpr DWORD kWindowedStyle = WS_OVERLAPPEDWINDOW;

    BOOL CALLBACK EnumMonitor(HMONITOR monitor, HDC, LPRECT, LPARAM user)
    {
        auto& list = *reinterpret_cast<std::vector<MonitorInfo>*>(user);
        MONITORINFOEXW info{};
        info.cbSize = sizeof(info);
        if (!GetMonitorInfoW(monitor, &info))
            return TRUE;

        MonitorInfo m;
        m.handle = monitor;
        m.name = info.szDevice;
        m.bounds = info.rcMonitor;
        m.workArea = info.rcWork;
        m.primary = (info.dwFlags & MONITORINFOF_PRIMARY) != 0;
        UINT dpiX = 96, dpiY = 96;
        if (SUCCEEDED(GetDpiForMonitor(monitor, MDT_EFFECTIVE_DPI, &dpiX, &dpiY)))
            m.dpi = dpiX;
        list.push_back(std::move(m));
        return TRUE;
    }
}

bool Window::Create(const Settings& settings)
{
    // Per-monitor DPI awareness: we render at native resolution on every monitor.
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);

    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.style = CS_HREDRAW | CS_VREDRAW;
    wc.lpfnWndProc = &Window::WndProc;
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.hIcon = LoadIconW(nullptr, IDI_APPLICATION);
    wc.hbrBackground = static_cast<HBRUSH>(GetStockObject(BLACK_BRUSH)); // opaque black before the first frame
    wc.lpszClassName = kClassName;
    RegisterClassExW(&wc);

    m_hwnd = CreateWindowExW(0, kClassName, L"NULLFACE", kFullscreenStyle, 0, 0, 1, 1, nullptr, nullptr,
                             wc.hInstance, this);
    if (!m_hwnd)
        return false;

    m_running = true;
    RefreshMonitors();
    Apply(settings);
    ShowWindow(m_hwnd, SW_SHOW);
    SetForegroundWindow(m_hwnd);
    return true;
}

void Window::Destroy()
{
    if (m_hwnd)
    {
        SetWindowLongPtrW(m_hwnd, GWLP_USERDATA, 0);
        DestroyWindow(m_hwnd);
        m_hwnd = nullptr;
    }
    UnregisterClassW(kClassName, GetModuleHandleW(nullptr));
}

void Window::RefreshMonitors()
{
    m_monitors.clear();
    EnumDisplayMonitors(nullptr, nullptr, &EnumMonitor, reinterpret_cast<LPARAM>(&m_monitors));
    // Primary first, then left-to-right: index 0 is always the primary display.
    std::stable_sort(m_monitors.begin(), m_monitors.end(), [](const MonitorInfo& a, const MonitorInfo& b) {
        if (a.primary != b.primary) return a.primary;
        return a.bounds.left != b.bounds.left ? a.bounds.left < b.bounds.left : a.bounds.top < b.bounds.top;
    });
}

void Window::Apply(const Settings& s)
{
    if (!m_hwnd)
        return;
    if (m_monitors.empty())
        RefreshMonitors();
    if (m_monitors.empty())
        return;

    // Fall back to the primary monitor if the requested one is not connected.
    m_monitorIndex = (s.monitorIndex >= 0 && s.monitorIndex < static_cast<int>(m_monitors.size())) ? s.monitorIndex : 0;
    const MonitorInfo& mon = m_monitors[static_cast<size_t>(m_monitorIndex)];
    m_applied = s;

    RECT r{};
    DWORD style = 0;
    if (s.fullscreen)
    {
        style = kFullscreenStyle;
        r = mon.bounds; // native resolution of the monitor
    }
    else
    {
        style = kWindowedStyle;
        const float scale = static_cast<float>(mon.dpi) / 96.0f;
        const LONG w = static_cast<LONG>(static_cast<float>(s.windowWidth) * scale);
        const LONG h = static_cast<LONG>(static_cast<float>(s.windowHeight) * scale);
        r = { 0, 0, w, h };
        AdjustWindowRectExForDpi(&r, style, FALSE, 0, mon.dpi);
        // Centre on the monitor's work area, keeping the window on screen.
        const LONG ow = std::min(r.right - r.left, mon.workArea.right - mon.workArea.left);
        const LONG oh = std::min(r.bottom - r.top, mon.workArea.bottom - mon.workArea.top);
        const LONG x = mon.workArea.left + (mon.workArea.right - mon.workArea.left - ow) / 2;
        const LONG y = mon.workArea.top + (mon.workArea.bottom - mon.workArea.top - oh) / 2;
        r = { x, y, x + ow, y + oh };
    }

    SetWindowLongPtrW(m_hwnd, GWL_STYLE, static_cast<LONG_PTR>(style | (IsWindowVisible(m_hwnd) ? WS_VISIBLE : 0)));
    SetWindowPos(m_hwnd, HWND_TOP, r.left, r.top, r.right - r.left, r.bottom - r.top, SWP_FRAMECHANGED | SWP_NOACTIVATE);
    m_dpi = GetDpiForWindow(m_hwnd);
    UpdateClientSize();
    m_resized = true;
}

bool Window::ProcessMessages()
{
    MSG msg;
    while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE))
    {
        if (msg.message == WM_QUIT)
            m_running = false;
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    if (m_running && m_minimized)
        WaitMessage(); // nothing visible: sleep instead of spinning
    return m_running;
}

void Window::UpdateClientSize()
{
    RECT rc{};
    GetClientRect(m_hwnd, &rc);
    const UINT w = static_cast<UINT>(rc.right - rc.left), h = static_cast<UINT>(rc.bottom - rc.top);
    if (w != m_width || h != m_height)
    {
        m_width = w;
        m_height = h;
        m_resized = true;
    }
}

LRESULT CALLBACK Window::WndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
{
    if (msg == WM_NCCREATE)
    {
        auto* self = static_cast<Window*>(reinterpret_cast<CREATESTRUCTW*>(lp)->lpCreateParams);
        self->m_hwnd = hwnd;
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
    }
    if (auto* self = reinterpret_cast<Window*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA)))
        return self->HandleMessage(msg, wp, lp);
    return DefWindowProcW(hwnd, msg, wp, lp);
}

LRESULT Window::HandleMessage(UINT msg, WPARAM wp, LPARAM lp)
{
    switch (msg)
    {
    case WM_SIZE:
        m_minimized = wp == SIZE_MINIMIZED;
        if (!m_minimized)
            UpdateClientSize();
        return 0;

    case WM_DPICHANGED:
        m_dpi = HIWORD(wp);
        m_resized = true;
        if (!m_applied.fullscreen)
        {
            // Windows suggests a rectangle that keeps the physical size.
            const RECT* r = reinterpret_cast<const RECT*>(lp);
            SetWindowPos(m_hwnd, nullptr, r->left, r->top, r->right - r->left, r->bottom - r->top,
                         SWP_NOZORDER | SWP_NOACTIVATE);
        }
        return 0;

    case WM_DISPLAYCHANGE:
        // Resolution or monitor layout changed: re-detect and re-fit.
        RefreshMonitors();
        Apply(m_applied);
        return 0;

    case WM_KEYDOWN:
        if (onKey && !(lp & (1 << 30))) // ignore auto-repeat
            onKey(static_cast<UINT>(wp));
        return 0;

    case WM_SYSKEYDOWN:
        if (wp == VK_F4) break;           // keep Alt+F4
        return 0;                         // no Alt menu beep

    case WM_CLOSE:
        DestroyWindow(m_hwnd);
        return 0;

    case WM_DESTROY:
        m_running = false;
        PostQuitMessage(0);
        return 0;

    default:
        break;
    }
    return DefWindowProcW(m_hwnd, msg, wp, lp);
}
