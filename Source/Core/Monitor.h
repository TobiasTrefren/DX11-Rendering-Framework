// Monitor.h: enumeration and selection of connected displays.
//
// Monitor identity
//   Id     The monitor's device-interface path from the Windows display
//          configuration API (e.g. "\\?\DISPLAY#DELA0FB#5&2d7f...#{e6f07b5f-...}").
//          It stays the same across reboots, cable/port order and desktop
//          rearrangement, so it is what Settings persists (window.monitorId).
//   Index  Position in GetMonitors(): primary first, then left-to-right,
//          top-to-bottom by desktop position. It is convenient for UIs and is
//          the fallback selector when the Id is unknown.
//
// Coordinates are virtual-desktop pixels; monitors left of or above the
// primary have negative coordinates, which all code here handles.

#pragma once

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

struct HMONITOR__;
struct HWND__;

namespace Gfx
{
    using MonitorHandle = HMONITOR__*;
    using NativeWindowHandle = HWND__*;

    struct IntRect
    {
        int Left = 0, Top = 0, Right = 0, Bottom = 0;
        [[nodiscard]] constexpr int Width() const noexcept { return Right - Left; }
        [[nodiscard]] constexpr int Height() const noexcept { return Bottom - Top; }
        [[nodiscard]] constexpr bool Contains(int x, int y) const noexcept { return x >= Left && x < Right && y >= Top && y < Bottom; }
        constexpr bool operator==(const IntRect&) const = default;
    };

    struct DisplayMode
    {
        std::uint32_t Width = 0, Height = 0;
        std::uint32_t RefreshRate = 0; // Hz
        constexpr bool operator==(const DisplayMode&) const = default;
    };

    struct MonitorInfo
    {
        std::string Id;               // stable identifier (see above)
        int Index = 0;                // position in the sorted list
        std::string Name;             // friendly name, e.g. "DELL U2720Q"
        std::string DeviceName;       // GDI device name, e.g. "\\.\DISPLAY1"
        std::uint32_t Width = 0;      // current resolution (physical pixels)
        std::uint32_t Height = 0;
        std::uint32_t RefreshRate = 0;  // Hz
        IntRect Bounds;               // desktop rectangle
        IntRect WorkArea;             // Bounds minus taskbar/docked bars
        std::uint32_t Dpi = 96;
        float DpiScale = 1.0f;        // Dpi / 96
        bool IsPrimary = false;
        std::vector<DisplayMode> Modes; // distinct 32-bpp modes, sorted large->small, high->low Hz
        MonitorHandle Handle = nullptr; // valid until the next display change / Refresh()
    };

    struct MonitorChanges
    {
        std::vector<std::string> Added;   // Ids
        std::vector<std::string> Removed; // Ids (disconnected since the last Refresh)
        [[nodiscard]] bool Any() const noexcept { return !Added.empty() || !Removed.empty(); }
    };

    class MonitorManager
    {
    public:
        // Re-enumerates displays. Returns what was connected/disconnected since
        // the previous call (the first call reports everything as Added).
        MonitorChanges Refresh();

        [[nodiscard]] const std::vector<MonitorInfo>& GetMonitors() const noexcept { return m_monitors; }
        [[nodiscard]] std::size_t GetCount() const noexcept { return m_monitors.size(); }
        [[nodiscard]] const MonitorInfo* GetMonitor(int index) const noexcept;
        [[nodiscard]] const MonitorInfo* FindById(std::string_view id) const noexcept;
        // Always valid: if enumeration found nothing, a 1920x1080 placeholder is returned.
        [[nodiscard]] const MonitorInfo& GetPrimary() const noexcept;
        // The monitor that contains most of the window (the "current application monitor").
        [[nodiscard]] const MonitorInfo* GetMonitorForWindow(NativeWindowHandle window) const noexcept;
        [[nodiscard]] bool IsConnected(std::string_view id) const noexcept { return FindById(id) != nullptr; }

        // Validated selection: by Id if connected, else by index if in range, else
        // the primary monitor. `usedFallback` reports when the requested monitor
        // was unavailable.
        [[nodiscard]] const MonitorInfo& Resolve(std::string_view id, int index, bool* usedFallback = nullptr) const noexcept;

    private:
        std::vector<MonitorInfo> m_monitors;
        MonitorInfo m_placeholder{ "", 0, "Default", "", 1920, 1080, 60, { 0, 0, 1920, 1080 }, { 0, 0, 1920, 1080 }, 96, 1.0f, true, {}, nullptr };
    };
}
