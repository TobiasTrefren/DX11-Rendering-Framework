// Window.h: Win32 window, monitor detection and display-mode switching.

#pragma once

#include "Settings.h"

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>

#include <functional>
#include <string>
#include <vector>

struct MonitorInfo
{
    HMONITOR handle = nullptr;
    std::wstring name;   // e.g. "\\.\DISPLAY1"
    RECT bounds{};       // desktop pixels (may be negative left of / above the primary)
    RECT workArea{};     // bounds minus the taskbar
    UINT dpi = 96;
    bool primary = false;
};

class Window
{
public:
    ~Window() { Destroy(); }

    bool Create(const Settings& settings);
    void Destroy();

    // Pumps pending messages. Returns false once the window was closed.
    bool ProcessMessages();

    // Re-applies monitor, fullscreen/windowed mode and size from `settings`.
    void Apply(const Settings& settings);

    void RefreshMonitors();
    const std::vector<MonitorInfo>& GetMonitors() const { return m_monitors; }
    int GetMonitorIndex() const { return m_monitorIndex; }

    HWND GetHandle() const { return m_hwnd; }
    UINT GetWidth() const { return m_width; }    // client size in pixels
    UINT GetHeight() const { return m_height; }
    UINT GetDpi() const { return m_dpi; }
    bool IsMinimized() const { return m_minimized; }

    // True once after the client size or DPI changed (the renderer must resize).
    bool ConsumeResize() { const bool r = m_resized; m_resized = false; return r; }

    std::function<void(UINT virtualKey)> onKey;

private:
    static LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp);
    LRESULT HandleMessage(UINT msg, WPARAM wp, LPARAM lp);
    void UpdateClientSize();

    HWND m_hwnd = nullptr;
    std::vector<MonitorInfo> m_monitors;
    Settings m_applied;       // last applied window settings
    int m_monitorIndex = 0;
    UINT m_width = 0, m_height = 0, m_dpi = 96;
    bool m_resized = false;
    bool m_minimized = false;
    bool m_running = false;
};
