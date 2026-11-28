// Logger.h: thread-safe leveled logging with timestamps and source locations.
//
// Usage:
//   LOG_INFO("Window created: {}x{}", width, height);
//   if (GFX_FAILED(hr, "CreateSwapChainForHwnd")) return false;
//
// Messages below the configured level cost one atomic load. The arguments
// are not formatted. Output goes to the Visual Studio debugger
// (OutputDebugString), optionally to a rotating log file, and optionally to
// stderr (for tests/tools). No console window is required.

#pragma once

#include <cstdint>
#include <filesystem>
#include <format>
#include <functional>
#include <optional>
#include <source_location>
#include <string>
#include <string_view>

namespace Gfx
{
    enum class LogLevel : std::uint8_t { Trace, Debug, Info, Warning, Error, Critical, Off };

    struct LoggerConfig
    {
        bool Enabled        = true;
        LogLevel Level      = LogLevel::Info;
        bool WriteToFile    = false;
        std::filesystem::path FilePath = "application.log";
        std::uint64_t MaxFileBytes = 4ull * 1024 * 1024; // rotate when exceeded
        int MaxRotatedFiles = 3;                         // application.1.log ... .N.log
        bool DebugOutput    = true;                      // OutputDebugString (Windows)
        bool StdErrOutput   = false;
    };

    class Logger
    {
    public:
        // Optional extra sink, e.g. an in-app console or a test capture.
        using Sink = std::function<void(LogLevel, std::string_view formattedLine)>;

        static void Configure(const LoggerConfig& config);
        [[nodiscard]] static LoggerConfig GetConfig();
        static void SetSink(Sink sink);

        [[nodiscard]] static bool IsEnabled(LogLevel level) noexcept;
        static void Write(LogLevel level, std::string_view message,
                          const std::source_location& where = std::source_location::current());

        // Logs "what failed: 0x887A0005 DXGI_ERROR_DEVICE_REMOVED (system message)" at Error level.
        static void WriteHResult(long hr, std::string_view what,
                                 const std::source_location& where = std::source_location::current());

        static void Flush();
        static void Shutdown(); // closes the log file (safe to call more than once)

        [[nodiscard]] static std::optional<LogLevel> ParseLevel(std::string_view name) noexcept;
        [[nodiscard]] static std::string_view LevelName(LogLevel level) noexcept;
    };

    // "0x887A0005 DXGI_ERROR_DEVICE_REMOVED: <system message>" (symbolic name for common D3D/DXGI codes).
    [[nodiscard]] std::string HResultToString(long hr);

    // Returns true (and logs) when `hr` is a failure code. HRESULT is a `long`,
    // so this header does not need <windows.h>.
    inline bool CheckFailed(long hr, std::string_view what,
                            const std::source_location& where = std::source_location::current())
    {
        if (hr >= 0)
            return false;
        Logger::WriteHResult(hr, what, where);
        return true;
    }
}

#define GFX_LOG(level, ...)                                                                      \
    do {                                                                                         \
        if (::Gfx::Logger::IsEnabled(level))                                                     \
            ::Gfx::Logger::Write(level, std::format(__VA_ARGS__), std::source_location::current()); \
    } while (0)

#define LOG_TRACE(...)    GFX_LOG(::Gfx::LogLevel::Trace, __VA_ARGS__)
#define LOG_DEBUG(...)    GFX_LOG(::Gfx::LogLevel::Debug, __VA_ARGS__)
#define LOG_INFO(...)     GFX_LOG(::Gfx::LogLevel::Info, __VA_ARGS__)
#define LOG_WARNING(...)  GFX_LOG(::Gfx::LogLevel::Warning, __VA_ARGS__)
#define LOG_ERROR(...)    GFX_LOG(::Gfx::LogLevel::Error, __VA_ARGS__)
#define LOG_CRITICAL(...) GFX_LOG(::Gfx::LogLevel::Critical, __VA_ARGS__)

// Evaluates to true when the HRESULT failed (and logs it with the call site).
#define GFX_FAILED(hr, what) ::Gfx::CheckFailed(static_cast<long>(hr), what, std::source_location::current())
