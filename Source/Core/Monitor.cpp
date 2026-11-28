// Monitor.cpp: display enumeration (GDI monitors + display configuration API).

#include "Monitor.h"

#include "Win32.h"

#include <shellscalingapi.h>

#include "Logger.h"
#include "StringUtils.h"

#include <algorithm>
#include <cwchar>
#include <tuple>
#include <unordered_set>

#if defined(_MSC_VER)
#pragma comment(lib, "shcore.lib")
#endif

namespace Gfx
{
    namespace
    {
        // Identity of an active display path from QueryDisplayConfig.
        struct DisplayTarget
        {
            std::wstring GdiDeviceName; // "\\.\DISPLAY1"
            std::string FriendlyName;   // "DELL U2720Q"
            std::string DevicePath;     // "\\?\DISPLAY#..."
        };

        std::string ToUtf8(const wchar_t* text)
        {
            return text ? WideToUtf8(std::wstring_view(text, std::wcslen(text))) : std::string();
        }

        IntRect ToIntRect(const RECT& r) noexcept
        {
            return { static_cast<int>(r.left), static_cast<int>(r.top), static_cast<int>(r.right), static_cast<int>(r.bottom) };
        }

        BOOL CALLBACK CollectMonitor(HMONITOR monitor, HDC, LPRECT, LPARAM user)
        {
            reinterpret_cast<std::vector<HMONITOR>*>(user)->push_back(monitor);
            return TRUE;
        }

        std::vector<DisplayTarget> QueryDisplayTargets()
        {
            std::vector<DISPLAYCONFIG_PATH_INFO> paths;
            std::vector<DISPLAYCONFIG_MODE_INFO> modes;
            LONG result = ERROR_SUCCESS;
            do
            {
                UINT32 pathCount = 0, modeCount = 0;
                if (GetDisplayConfigBufferSizes(QDC_ONLY_ACTIVE_PATHS, &pathCount, &modeCount) != ERROR_SUCCESS)
                    return {};
                paths.resize(pathCount);
                modes.resize(modeCount);
                result = QueryDisplayConfig(QDC_ONLY_ACTIVE_PATHS, &pathCount, paths.data(), &modeCount, modes.data(), nullptr);
                if (result == ERROR_SUCCESS)
                    paths.resize(pathCount);
            } while (result == ERROR_INSUFFICIENT_BUFFER);

            if (result != ERROR_SUCCESS)
            {
                LOG_WARNING("QueryDisplayConfig failed ({}); using fallback monitor names", static_cast<long>(result));
                return {};
            }

            std::vector<DisplayTarget> targets;
            targets.reserve(paths.size());
            for (const DISPLAYCONFIG_PATH_INFO& path : paths)
            {
                DISPLAYCONFIG_SOURCE_DEVICE_NAME source{};
                source.header.type = DISPLAYCONFIG_DEVICE_INFO_GET_SOURCE_NAME;
                source.header.size = sizeof(source);
                source.header.adapterId = path.sourceInfo.adapterId;
                source.header.id = path.sourceInfo.id;
                if (DisplayConfigGetDeviceInfo(&source.header) != ERROR_SUCCESS)
                    continue;

                DISPLAYCONFIG_TARGET_DEVICE_NAME target{};
                target.header.type = DISPLAYCONFIG_DEVICE_INFO_GET_TARGET_NAME;
                target.header.size = sizeof(target);
                target.header.adapterId = path.targetInfo.adapterId;
                target.header.id = path.targetInfo.id;
                if (DisplayConfigGetDeviceInfo(&target.header) != ERROR_SUCCESS)
                    continue;

                DisplayTarget entry;
                entry.GdiDeviceName = source.viewGdiDeviceName;
                entry.FriendlyName = ToUtf8(target.monitorFriendlyDeviceName);
                entry.DevicePath = ToUtf8(target.monitorDevicePath);
                targets.push_back(std::move(entry));
            }
            return targets;
        }

        std::vector<DisplayMode> EnumerateModes(const wchar_t* device)
        {
            std::vector<DisplayMode> modes;
            DEVMODEW dm{};
            dm.dmSize = sizeof(dm);
            for (DWORD i = 0; EnumDisplaySettingsExW(device, i, &dm, 0); ++i)
            {
                if (dm.dmBitsPerPel == 32 && dm.dmPelsWidth > 0 && dm.dmPelsHeight > 0)
                    modes.push_back({ dm.dmPelsWidth, dm.dmPelsHeight, dm.dmDisplayFrequency });
                dm = DEVMODEW{};
                dm.dmSize = sizeof(dm);
            }

            std::sort(modes.begin(), modes.end(), [](const DisplayMode& a, const DisplayMode& b) {
                const std::uint64_t areaA = std::uint64_t(a.Width) * a.Height;
                const std::uint64_t areaB = std::uint64_t(b.Width) * b.Height;
                if (areaA != areaB) return areaA > areaB;
                if (a.Width != b.Width) return a.Width > b.Width; // same area, different aspect: keep deterministic
                if (a.Height != b.Height) return a.Height > b.Height;
                return a.RefreshRate > b.RefreshRate;
            });
            modes.erase(std::unique(modes.begin(), modes.end()), modes.end());
            return modes;
        }
    }

    MonitorChanges MonitorManager::Refresh()
    {
        std::vector<HMONITOR> handles;
        EnumDisplayMonitors(nullptr, nullptr, &CollectMonitor, reinterpret_cast<LPARAM>(&handles));

        const std::vector<DisplayTarget> targets = QueryDisplayTargets();

        std::vector<MonitorInfo> monitors;
        monitors.reserve(handles.size());
        for (HMONITOR handle : handles)
        {
            MONITORINFOEXW mi{};
            mi.cbSize = sizeof(mi);
            if (!GetMonitorInfoW(handle, reinterpret_cast<MONITORINFO*>(&mi)))
                continue;

            MonitorInfo info;
            info.Handle = handle;
            info.Bounds = ToIntRect(mi.rcMonitor);
            info.WorkArea = ToIntRect(mi.rcWork);
            info.IsPrimary = (mi.dwFlags & MONITORINFOF_PRIMARY) != 0;
            info.DeviceName = ToUtf8(mi.szDevice);

            DEVMODEW dm{};
            dm.dmSize = sizeof(dm);
            if (EnumDisplaySettingsExW(mi.szDevice, ENUM_CURRENT_SETTINGS, &dm, 0))
            {
                info.Width = dm.dmPelsWidth;
                info.Height = dm.dmPelsHeight;
                info.RefreshRate = dm.dmDisplayFrequency;
            }
            if (info.Width == 0 || info.Height == 0)
            {
                info.Width = static_cast<std::uint32_t>(std::max(info.Bounds.Width(), 1));
                info.Height = static_cast<std::uint32_t>(std::max(info.Bounds.Height(), 1));
            }
            info.Modes = EnumerateModes(mi.szDevice);

            UINT dpiX = 96, dpiY = 96;
            if (FAILED(GetDpiForMonitor(handle, MDT_EFFECTIVE_DPI, &dpiX, &dpiY)) || dpiX == 0)
                dpiX = 96;
            info.Dpi = dpiX;
            info.DpiScale = static_cast<float>(dpiX) / 96.0f;

            // Stable id + friendly name. In clone mode several paths share a
            // source: the first one wins.
            const auto target = std::find_if(targets.begin(), targets.end(), [&](const DisplayTarget& t) {
                return t.GdiDeviceName == mi.szDevice;
            });
            if (target != targets.end())
            {
                info.Id = target->DevicePath;
                info.Name = target->FriendlyName;
            }
            if (info.Id.empty() || info.Name.empty())
            {
                DISPLAY_DEVICEW dd{};
                dd.cb = sizeof(dd);
                if (EnumDisplayDevicesW(mi.szDevice, 0, &dd, EDD_GET_DEVICE_INTERFACE_NAME))
                {
                    if (info.Id.empty())
                        info.Id = ToUtf8(dd.DeviceID);
                    if (info.Name.empty())
                        info.Name = ToUtf8(dd.DeviceString);
                }
            }
            if (info.Id.empty())
                info.Id = info.DeviceName;

            monitors.push_back(std::move(info));
        }

        std::stable_sort(monitors.begin(), monitors.end(), [](const MonitorInfo& a, const MonitorInfo& b) {
            return std::make_tuple(!a.IsPrimary, a.Bounds.Left, a.Bounds.Top) <
                   std::make_tuple(!b.IsPrimary, b.Bounds.Left, b.Bounds.Top);
        });
        for (std::size_t i = 0; i < monitors.size(); ++i)
        {
            monitors[i].Index = static_cast<int>(i);
            if (monitors[i].Name.empty())
                monitors[i].Name = std::format("Display {}", i + 1);
        }

        // Diff against the previous enumeration.
        MonitorChanges changes;
        std::unordered_set<std::string> previousIds;
        for (const MonitorInfo& m : m_monitors)
            previousIds.insert(m.Id);
        std::unordered_set<std::string> currentIds;
        for (const MonitorInfo& m : monitors)
        {
            currentIds.insert(m.Id);
            if (!previousIds.contains(m.Id))
                changes.Added.push_back(m.Id);
        }
        for (const MonitorInfo& m : m_monitors)
        {
            if (!currentIds.contains(m.Id))
            {
                changes.Removed.push_back(m.Id);
                LOG_WARNING("Monitor disconnected: '{}' ({})", m.Name, m.Id);
            }
        }

        m_monitors = std::move(monitors);

        if (m_monitors.empty())
        {
            LOG_WARNING("No monitors found; using a {}x{} placeholder", m_placeholder.Width, m_placeholder.Height);
        }
        else
        {
            LOG_INFO("Monitors: {} connected", m_monitors.size());
            for (const MonitorInfo& m : m_monitors)
            {
                LOG_INFO("  [{}] {} {}x{}@{}Hz bounds ({}, {})-({}, {}) dpi {} ({:.0f}%){}", m.Index, m.Name, m.Width,
                         m.Height, m.RefreshRate, m.Bounds.Left, m.Bounds.Top, m.Bounds.Right, m.Bounds.Bottom, m.Dpi,
                         m.DpiScale * 100.0f, m.IsPrimary ? " primary" : "");
            }
        }
        return changes;
    }

    const MonitorInfo* MonitorManager::GetMonitor(int index) const noexcept
    {
        if (index < 0 || static_cast<std::size_t>(index) >= m_monitors.size())
            return nullptr;
        return &m_monitors[static_cast<std::size_t>(index)];
    }

    const MonitorInfo* MonitorManager::FindById(std::string_view id) const noexcept
    {
        if (id.empty())
            return nullptr;
        for (const MonitorInfo& m : m_monitors)
        {
            if (m.Id == id)
                return &m;
        }
        return nullptr;
    }

    const MonitorInfo& MonitorManager::GetPrimary() const noexcept
    {
        for (const MonitorInfo& m : m_monitors)
        {
            if (m.IsPrimary)
                return m;
        }
        return m_monitors.empty() ? m_placeholder : m_monitors.front();
    }

    const MonitorInfo* MonitorManager::GetMonitorForWindow(NativeWindowHandle window) const noexcept
    {
        if (!window)
            return nullptr;
        HMONITOR handle = MonitorFromWindow(window, MONITOR_DEFAULTTONEAREST);
        if (!handle)
            return nullptr;
        for (const MonitorInfo& m : m_monitors)
        {
            if (m.Handle == handle)
                return &m;
        }

        // Handles are stale (display change since the last Refresh): match by bounds.
        MONITORINFO mi{};
        mi.cbSize = sizeof(mi);
        if (!GetMonitorInfoW(handle, &mi))
            return nullptr;
        const IntRect bounds = ToIntRect(mi.rcMonitor);
        for (const MonitorInfo& m : m_monitors)
        {
            if (m.Bounds == bounds)
                return &m;
        }
        return nullptr;
    }

    const MonitorInfo& MonitorManager::Resolve(std::string_view id, int index, bool* usedFallback) const noexcept
    {
        if (const MonitorInfo* byId = FindById(id))
        {
            if (usedFallback) *usedFallback = false;
            return *byId;
        }
        if (const MonitorInfo* byIndex = GetMonitor(index))
        {
            if (usedFallback) *usedFallback = !id.empty();
            return *byIndex;
        }
        if (usedFallback) *usedFallback = true;
        return GetPrimary();
    }
}
