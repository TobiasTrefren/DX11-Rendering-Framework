// Window.h: native Win32 window for Direct3D 11 rendering.
//
// Modes (see Settings.h WindowMode)
//   BorderlessFullscreen  WS_POPUP covering the monitor's full bounds (default)
//   ExclusiveFullscreen   same popup; the Renderer then switches the swap chain
//                         to DXGI exclusive fullscreen on that monitor
//   Windowed              WS_OVERLAPPEDWINDOW, resizable
//   WindowedFixed         caption + system menu, no resize border/maximize
// Mode, size and monitor can all change at runtime; ApplyLayout() does it in
// a single SetWindowPos, so the swap chain sees exactly one resize.
//
// DPI: the process is per-monitor-v2 aware (manifest + runtime call). Client
// sizes are physical pixels. WM_DPICHANGED is honored for windowed modes and
// re-fits fullscreen modes to the monitor.
//
// The window class background brush is the configured background color, so
// the very first frame (before D3D presents) is already black, not white.

#pragma once

#include "../Rendering/Color.h"
#include "Monitor.h"
#include "Settings.h"

#include <cstdint>
#include <functional>
#include <string>
#include <string_view>

#ifdef CreateWindow
#undef CreateWindow // <windows.h> macro; see Core/Win32.h
#endif

namespace Gfx
{
    struct WindowDesc
    {
        std::string Title = "DirectX Application";
        WindowMode Mode = WindowMode::BorderlessFullscreen;
        int Width = 1920;    // client size (windowed modes, or fullscreen without native resolution)
        int Height = 1080;
        int PositionX = 0;   // windowed: offset from the monitor work-area origin
        int PositionY = 0;
        bool UseNativeResolution = true;
        Color Background = Colors::Black;
    };

    struct WindowPosition
    {
        int X = 0, Y = 0;
    };

    // Event callbacks; unset callbacks are ignored. They are invoked from ProcessMessages().
    struct WindowEvents
    {
        std::function<void(std::uint32_t width, std::uint32_t height)> OnResize;     // client size changed (not while minimized)
        std::function<void(bool minimized)> OnMinimize;
        std::function<void(std::uint32_t dpi, float scale)> OnDpiChanged;
        std::function<void()> OnDisplayChange;                                        // WM_DISPLAYCHANGE / device changes
        std::function<void(bool active)> OnActivate;
        std::function<void(std::uint32_t virtualKey, bool down, bool repeat)> OnKey;
        std::function<void(char32_t codepoint)> OnChar;
        std::function<void(int x, int y)> OnMouseMove;                               // client pixels
        std::function<void(int button, bool down)> OnMouseButton;                    // 0 left, 1 right, 2 middle
        std::function<void(float wheelDelta)> OnMouseWheel;                           // notches (+ away from user)
        std::function<bool()> OnCloseRequested;                                       // return false to veto
    };

    class Window
    {
    public:
        Window() = default;
        ~Window();
        Window(const Window&) = delete;
        Window& operator=(const Window&) = delete;

        // Creates (hidden) on `monitor`. Call Show() afterwards.
        bool CreateWindow(const WindowDesc& desc, const MonitorInfo& monitor);
        void DestroyWindow();

        void Show();
        void Hide();

        // Client size in pixels (windowed modes; fullscreen modes ignore it
        // unless native resolution is disabled, then the popup is centred).
        void Resize(int clientWidth, int clientHeight);
        // Outer top-left in desktop coordinates (windowed modes).
        void SetPosition(int x, int y);
        // Moves to another monitor, keeping the current mode.
        void SetMonitor(const MonitorInfo& monitor);
        void SetWindowMode(WindowMode mode);
        // Mode + size + position + monitor in one step (used when settings change).
        void ApplyLayout(const WindowDesc& desc, const MonitorInfo& monitor);
        void SetBackgroundColor(const Color& color);
        void SetTitle(std::string_view title);

        [[nodiscard]] int GetWidth() const noexcept { return m_clientWidth; }
        [[nodiscard]] int GetHeight() const noexcept { return m_clientHeight; }
        [[nodiscard]] WindowPosition GetPosition() const noexcept;
        [[nodiscard]] NativeWindowHandle GetHandle() const noexcept { return m_hwnd; }
        [[nodiscard]] WindowMode GetWindowMode() const noexcept { return m_desc.Mode; }
        [[nodiscard]] const MonitorInfo& GetMonitor() const noexcept { return m_monitor; }
        [[nodiscard]] std::uint32_t GetDpi() const noexcept { return m_dpi; }
        [[nodiscard]] float GetDpiScale() const noexcept { return static_cast<float>(m_dpi) / 96.0f; }
        [[nodiscard]] bool IsMinimized() const noexcept { return m_minimized; }
        [[nodiscard]] bool IsFocused() const noexcept { return m_focused; }

        // False after the window was closed/destroyed or WM_QUIT was received.
        [[nodiscard]] bool IsRunning() const noexcept { return m_running; }
        // Dispatches all pending messages without blocking. Returns IsRunning().
        bool ProcessMessages();
        // Blocks until at least one message arrives (used while minimized to avoid spinning).
        void WaitForMessages();

        [[nodiscard]] WindowEvents& Events() noexcept { return m_events; }

        // Internal: called by the window procedure.
        std::intptr_t HandleMessage(std::uint32_t message, std::uintptr_t wParam, std::intptr_t lParam);

    private:
        void ApplyStyleAndBounds();
        void UpdateClientSize();

        NativeWindowHandle m_hwnd = nullptr;
        void* m_backgroundBrush = nullptr; // HBRUSH
        WindowDesc m_desc;
        MonitorInfo m_monitor;
        WindowEvents m_events;
        int m_clientWidth = 0, m_clientHeight = 0;
        std::uint32_t m_dpi = 96;
        bool m_running = false;
        bool m_minimized = false;
        bool m_focused = false;
        bool m_applyingLayout = false; // suppress intermediate WM_SIZE events
        bool m_layoutPending = false;  // layout changed while minimized; applied on restore
        char16_t m_highSurrogate = 0;  // WM_CHAR surrogate-pair assembly

        friend struct WindowProcAccess; // Window.cpp: binds the HWND during WM_NCCREATE
    };

    // Opts the process into per-monitor-v2 DPI awareness (no-op if already set by the manifest).
    void EnableDpiAwareness() noexcept;
}
