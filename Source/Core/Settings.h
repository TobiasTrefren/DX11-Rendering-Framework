// Settings.h: centralized, strongly typed application configuration.
//
// * One AppSettings value holds every configurable property; defaults live
//   only here (the member initializers below).
// * JSON (de)serialization with validation: invalid values fall back to the
//   default or are clamped, with a warning per problem.
// * Runtime updates: every change goes through ApplySettings(), which
//   validates, diffs the old and new values, and notifies subscribers with a
//   SettingsChange bitmask. Each component reacts only to the bits it owns,
//   so toggling VSync never recreates fonts, changing the font never touches
//   the swap chain, and so on.

#pragma once

#include "../Math/Camera.h"          // ProjectionType
#include "../Rendering/Color.h"
#include "Logger.h"                  // LogLevel

#include <cstdint>
#include <filesystem>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace Gfx
{
    enum class WindowMode : std::uint8_t
    {
        BorderlessFullscreen, // borderless popup covering the whole monitor (default)
        ExclusiveFullscreen,  // DXGI exclusive fullscreen; falls back to borderless if unsupported
        Windowed,             // resizable, decorated window
        WindowedFixed,        // decorated window with a fixed client size
    };

    struct WindowSettings
    {
        std::string Title        = "DirectX Application";
        WindowMode Mode          = WindowMode::BorderlessFullscreen;
        int MonitorIndex         = 0;       // fallback when MonitorId is empty or not found
        std::string MonitorId    = {};      // stable device path (preferred)
        bool UseNativeResolution = true;    // fullscreen modes: use the monitor's resolution
        int Width                = 1920;    // client size for windowed / non-native fullscreen
        int Height               = 1080;
        int PositionX            = 0;       // windowed: offset from the monitor's work-area origin
        int PositionY            = 0;
        bool Resizable           = true;    // kept in sync with Mode (Windowed vs WindowedFixed)
        Color BackgroundColor    = Colors::Black;
        bool operator==(const WindowSettings&) const = default;
    };

    struct RenderingSettings
    {
        bool VSync         = false;
        int TargetFPS      = 240;   // 0 = unlimited; ignored while VSync is on
        bool AntiAliasing  = true;
        int MsaaSamples    = 4;     // 2, 4 or 8 (clamped to hardware support)
        int BufferCount    = 2;     // 2..4 swap-chain buffers (flip model)
        bool AllowTearing  = true;  // variable refresh / uncapped presentation when VSync is off
        bool operator==(const RenderingSettings&) const = default;
    };

    struct FontSettings
    {
        std::string Family = "Segoe UI";
        float Size         = 14.0f; // DIPs (scaled by monitor DPI)
        int Weight         = 400;   // 100..950 (DWRITE_FONT_WEIGHT)
        bool Italic        = false;
        bool AntiAliasing  = true;
        bool operator==(const FontSettings&) const = default;
    };

    struct CameraSettings
    {
        float FieldOfView        = 90.0f;  // vertical, degrees
        float NearPlane          = 0.1f;
        float FarPlane           = 1000.0f;
        ProjectionType Projection = ProjectionType::Perspective;
        float OrthographicHeight = 20.0f;  // world units
        bool operator==(const CameraSettings&) const = default;
    };

    struct PerformanceSettings
    {
        bool ShowFPS        = false;
        bool ShowFrameTime  = false;
        bool ShowStatistics = false;
        int HistorySize     = 240;   // frame-time samples kept for the graph
        bool operator==(const PerformanceSettings&) const = default;
    };

    struct LoggingSettings
    {
        bool Enabled     = true;
        LogLevel Level   = LogLevel::Info;
        bool WriteToFile = false;
        bool operator==(const LoggingSettings&) const = default;
    };

    struct AppSettings
    {
        static constexpr int kCurrentVersion = 1;

        int Version = kCurrentVersion;
        WindowSettings Window;
        RenderingSettings Rendering;
        FontSettings Font;
        CameraSettings Camera;
        PerformanceSettings Performance;
        LoggingSettings Logging;
        bool operator==(const AppSettings&) const = default;
    };

    // Which parts of the settings changed. Subscribers filter on these bits.
    enum class SettingsChange : std::uint32_t
    {
        None            = 0,
        WindowTitle     = 1u << 0,
        WindowLayout    = 1u << 1, // mode, monitor, resolution, position, resizable
        BackgroundColor = 1u << 2,
        Presentation    = 1u << 3, // vsync, target FPS (no resource changes)
        AntiAliasing    = 1u << 4, // MSAA target only
        SwapChain       = 1u << 5, // buffer count, tearing (swap-chain recreation)
        Font            = 1u << 6,
        Camera          = 1u << 7,
        Performance     = 1u << 8,
        Logging         = 1u << 9,
        All             = (1u << 10) - 1,
    };
    [[nodiscard]] constexpr SettingsChange operator|(SettingsChange a, SettingsChange b) noexcept
    {
        return static_cast<SettingsChange>(static_cast<std::uint32_t>(a) | static_cast<std::uint32_t>(b));
    }
    [[nodiscard]] constexpr SettingsChange operator&(SettingsChange a, SettingsChange b) noexcept
    {
        return static_cast<SettingsChange>(static_cast<std::uint32_t>(a) & static_cast<std::uint32_t>(b));
    }
    constexpr SettingsChange& operator|=(SettingsChange& a, SettingsChange b) noexcept { return a = a | b; }
    [[nodiscard]] constexpr bool Any(SettingsChange c) noexcept { return c != SettingsChange::None; }

    [[nodiscard]] std::string_view ToString(WindowMode mode) noexcept;
    [[nodiscard]] std::optional<WindowMode> ParseWindowMode(std::string_view s) noexcept;
    [[nodiscard]] std::string_view ToString(ProjectionType type) noexcept;
    [[nodiscard]] std::optional<ProjectionType> ParseProjectionType(std::string_view s) noexcept;

    class Settings
    {
    public:
        using Listener   = std::function<void(const AppSettings& settings, SettingsChange changed)>;
        using ListenerId = std::uint32_t;

        explicit Settings(std::filesystem::path filePath = {});

        [[nodiscard]] const AppSettings& GetSettings() const noexcept { return m_settings; }
        [[nodiscard]] const std::filesystem::path& GetFilePath() const noexcept { return m_filePath; }
        void SetFilePath(std::filesystem::path path) { m_filePath = std::move(path); }

        // Loads and applies the file. If it is missing, keeps the current values
        // and writes a default file. If it is malformed, keeps the current values
        // and logs the parse error (the bad file is not overwritten). Returns true
        // when the file was read.
        bool LoadSettings();
        // Writes atomically (temp file + rename). Returns false on I/O failure.
        bool SaveSettings() const;
        // Validates, stores and notifies subscribers of what changed. Returns the change mask.
        SettingsChange ApplySettings(const AppSettings& settings);
        SettingsChange ResetSettings();

        // Convenience mutators (all go through ApplySettings).
        SettingsChange Update(const std::function<void(AppSettings&)>& mutate);
        SettingsChange SetMonitor(int index, std::string_view stableId);
        SettingsChange SetWindowMode(WindowMode mode);
        SettingsChange SetResolution(int width, int height);
        SettingsChange SetVSync(bool enabled);
        SettingsChange SetTargetFPS(int fps);
        SettingsChange SetAntiAliasing(bool enabled);
        SettingsChange SetFont(const FontSettings& font);
        SettingsChange SetBackgroundColor(const Color& color);

        // `mask` selects which changes the listener receives.
        ListenerId Subscribe(SettingsChange mask, Listener listener);
        void Unsubscribe(ListenerId id);

        // ---- Pure functions (no I/O, used by tests) ----------------------
        [[nodiscard]] static std::string Serialize(const AppSettings& settings);
        // Missing fields keep their defaults. Problems are appended to `warnings`.
        // Returns nullopt only if the text is not valid JSON (or not an object).
        [[nodiscard]] static std::optional<AppSettings> Deserialize(std::string_view json,
                                                                    std::vector<std::string>* warnings = nullptr);
        // Clamps/corrects out-of-range values; returns the corrected copy.
        [[nodiscard]] static AppSettings Validate(const AppSettings& settings,
                                                  std::vector<std::string>* warnings = nullptr);
        [[nodiscard]] static SettingsChange Diff(const AppSettings& before, const AppSettings& after) noexcept;

    private:
        struct Subscription
        {
            ListenerId Id;
            SettingsChange Mask;
            Listener Callback;
        };

        std::filesystem::path m_filePath;
        AppSettings m_settings;
        std::vector<Subscription> m_listeners;
        ListenerId m_nextId = 1;
    };
}
