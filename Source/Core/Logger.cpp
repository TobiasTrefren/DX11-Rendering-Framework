#include "Logger.h"

#include <array>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <ctime>
#include <fstream>
#include <mutex>

#if defined(_WIN32)
#include "Win32.h"
#endif

namespace Gfx
{
namespace
{
    struct LoggerState
    {
        std::mutex Mutex;
        LoggerConfig Config;
        std::ofstream File;
        std::uint64_t FileBytes = 0;
        Logger::Sink Sink;
        // Fast-path filter: the minimum enabled level, or Off when disabled.
        std::atomic<std::uint8_t> MinLevel{ static_cast<std::uint8_t>(LogLevel::Info) };
    };

    LoggerState& State()
    {
        static LoggerState state; // constructed on first use; thread-safe init
        return state;
    }

    constexpr std::array<std::string_view, 7> kLevelNames = { "TRACE", "DEBUG", "INFO", "WARN", "ERROR", "CRIT", "OFF" };

    std::string_view FileName(std::string_view path) noexcept
    {
        const std::size_t slash = path.find_last_of("/\\");
        return slash == std::string_view::npos ? path : path.substr(slash + 1);
    }

    std::string Timestamp()
    {
        using namespace std::chrono;
        const auto now = system_clock::now();
        const std::time_t t = system_clock::to_time_t(now);
        const auto ms = duration_cast<milliseconds>(now.time_since_epoch()).count() % 1000;
        std::tm local{};
#if defined(_WIN32)
        localtime_s(&local, &t);
#else
        localtime_r(&t, &local);
#endif
        char buf[32];
        std::snprintf(buf, sizeof(buf), "%04d-%02d-%02d %02d:%02d:%02d.%03d", local.tm_year + 1900, local.tm_mon + 1,
                      local.tm_mday, local.tm_hour, local.tm_min, local.tm_sec, static_cast<int>(ms));
        return buf;
    }

    std::filesystem::path RotatedPath(const std::filesystem::path& base, int index)
    {
        std::filesystem::path p = base;
        p.replace_extension(std::to_string(index) + base.extension().string());
        return p;
    }

    // Caller holds the mutex.
    void OpenFile(LoggerState& s)
    {
        s.File.close();
        s.FileBytes = 0;
        if (!s.Config.Enabled || !s.Config.WriteToFile)
            return;
        std::error_code ec;
        if (s.Config.FilePath.has_parent_path())
            std::filesystem::create_directories(s.Config.FilePath.parent_path(), ec);
        s.File.open(s.Config.FilePath, std::ios::out | std::ios::app | std::ios::binary);
        if (s.File)
            s.FileBytes = static_cast<std::uint64_t>(std::filesystem::file_size(s.Config.FilePath, ec));
    }

    // Caller holds the mutex. application.log -> application.1.log -> ... -> dropped.
    void RotateIfNeeded(LoggerState& s)
    {
        if (!s.File || s.FileBytes < s.Config.MaxFileBytes)
            return;
        s.File.close();
        std::error_code ec;
        const int keep = std::max(s.Config.MaxRotatedFiles, 0);
        if (keep > 0)
        {
            std::filesystem::remove(RotatedPath(s.Config.FilePath, keep), ec);
            for (int i = keep - 1; i >= 1; --i)
                std::filesystem::rename(RotatedPath(s.Config.FilePath, i), RotatedPath(s.Config.FilePath, i + 1), ec);
            std::filesystem::rename(s.Config.FilePath, RotatedPath(s.Config.FilePath, 1), ec);
        }
        else
        {
            std::filesystem::remove(s.Config.FilePath, ec);
        }
        OpenFile(s);
    }

#if defined(_WIN32)
    void DebugOut(std::string_view utf8)
    {
        // Convert to UTF-16 so non-ASCII text shows correctly in the debugger.
        const int len = MultiByteToWideChar(CP_UTF8, 0, utf8.data(), static_cast<int>(utf8.size()), nullptr, 0);
        std::wstring wide(static_cast<std::size_t>(len), L'\0');
        MultiByteToWideChar(CP_UTF8, 0, utf8.data(), static_cast<int>(utf8.size()), wide.data(), len);
        OutputDebugStringW(wide.c_str());
    }
#endif

    std::string_view KnownHResultName(long hr) noexcept
    {
        switch (static_cast<std::uint32_t>(hr))
        {
        case 0x887A0005ul: return "DXGI_ERROR_DEVICE_REMOVED";
        case 0x887A0006ul: return "DXGI_ERROR_DEVICE_HUNG";
        case 0x887A0007ul: return "DXGI_ERROR_DEVICE_RESET";
        case 0x887A0020ul: return "DXGI_ERROR_DRIVER_INTERNAL_ERROR";
        case 0x887A0001ul: return "DXGI_ERROR_INVALID_CALL";
        case 0x887A0002ul: return "DXGI_ERROR_NOT_FOUND";
        case 0x887A0004ul: return "DXGI_ERROR_UNSUPPORTED";
        case 0x887A0022ul: return "DXGI_ERROR_NOT_CURRENTLY_AVAILABLE";
        case 0x887A002Bul: return "DXGI_ERROR_ACCESS_DENIED";
        case 0x80070057ul: return "E_INVALIDARG";
        case 0x8007000Eul: return "E_OUTOFMEMORY";
        case 0x80004001ul: return "E_NOTIMPL";
        case 0x80004005ul: return "E_FAIL";
        case 0x80004002ul: return "E_NOINTERFACE";
        case 0x80070002ul: return "ERROR_FILE_NOT_FOUND";
        case 0x80070003ul: return "ERROR_PATH_NOT_FOUND";
        case 0x88982F50ul: return "WINCODEC_ERR_COMPONENTNOTFOUND";
        case 0x88982F07ul: return "WINCODEC_ERR_UNKNOWNIMAGEFORMAT";
        case 0x8899000Cul: return "D2DERR_RECREATE_TARGET";
        default:           return {};
        }
    }
}

void Logger::Configure(const LoggerConfig& config)
{
    LoggerState& s = State();
    std::scoped_lock lock(s.Mutex);
    const bool fileChanged = config.WriteToFile != s.Config.WriteToFile || config.FilePath != s.Config.FilePath ||
                             config.Enabled != s.Config.Enabled || !s.File.is_open();
    s.Config = config;
    s.MinLevel.store(static_cast<std::uint8_t>(config.Enabled ? config.Level : LogLevel::Off), std::memory_order_relaxed);
    if (fileChanged)
        OpenFile(s);
}

LoggerConfig Logger::GetConfig()
{
    LoggerState& s = State();
    std::scoped_lock lock(s.Mutex);
    return s.Config;
}

void Logger::SetSink(Sink sink)
{
    LoggerState& s = State();
    std::scoped_lock lock(s.Mutex);
    s.Sink = std::move(sink);
}

bool Logger::IsEnabled(LogLevel level) noexcept
{
    return level != LogLevel::Off &&
           static_cast<std::uint8_t>(level) >= State().MinLevel.load(std::memory_order_relaxed);
}

void Logger::Write(LogLevel level, std::string_view message, const std::source_location& where)
{
    if (!IsEnabled(level))
        return;

    // Format outside the lock; only output is serialized.
    const std::string line = std::format("{} [{:<5}] {}:{} | {}\n", Timestamp(), LevelName(level),
                                         FileName(where.file_name()), where.line(), message);

    LoggerState& s = State();
    std::scoped_lock lock(s.Mutex);
#if defined(_WIN32)
    if (s.Config.DebugOutput)
        DebugOut(line);
#endif
    if (s.Config.StdErrOutput)
        std::fwrite(line.data(), 1, line.size(), stderr);
    if (s.File)
    {
        s.File.write(line.data(), static_cast<std::streamsize>(line.size()));
        s.FileBytes += line.size();
        if (level >= LogLevel::Error)
            s.File.flush(); // keep the important lines even if the process dies
        RotateIfNeeded(s);
    }
    if (s.Sink)
        s.Sink(level, line);
}

void Logger::WriteHResult(long hr, std::string_view what, const std::source_location& where)
{
    if (IsEnabled(LogLevel::Error))
        Write(LogLevel::Error, std::format("{} failed: {}", what, HResultToString(hr)), where);
}

void Logger::Flush()
{
    LoggerState& s = State();
    std::scoped_lock lock(s.Mutex);
    if (s.File)
        s.File.flush();
}

void Logger::Shutdown()
{
    LoggerState& s = State();
    std::scoped_lock lock(s.Mutex);
    s.File.close();
    s.Sink = nullptr;
}

std::optional<LogLevel> Logger::ParseLevel(std::string_view name) noexcept
{
    auto eq = [&](std::string_view a) {
        if (a.size() != name.size()) return false;
        for (std::size_t i = 0; i < a.size(); ++i)
            if ((name[i] | 0x20) != a[i]) return false; // ASCII case-insensitive (a is lowercase)
        return true;
    };
    if (eq("trace"))                   return LogLevel::Trace;
    if (eq("debug"))                   return LogLevel::Debug;
    if (eq("info"))                    return LogLevel::Info;
    if (eq("warning") || eq("warn"))   return LogLevel::Warning;
    if (eq("error"))                   return LogLevel::Error;
    if (eq("critical") || eq("crit"))  return LogLevel::Critical;
    if (eq("off") || eq("none"))       return LogLevel::Off;
    return std::nullopt;
}

std::string_view Logger::LevelName(LogLevel level) noexcept
{
    const auto i = static_cast<std::size_t>(level);
    return i < kLevelNames.size() ? kLevelNames[i] : "?";
}

std::string HResultToString(long hr)
{
    std::string out = std::format("0x{:08X}", static_cast<std::uint32_t>(hr));
    if (const std::string_view name = KnownHResultName(hr); !name.empty())
        out += std::format(" {}", name);
#if defined(_WIN32)
    wchar_t* buffer = nullptr;
    const DWORD len = FormatMessageW(FORMAT_MESSAGE_ALLOCATE_BUFFER | FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS,
                                     nullptr, static_cast<DWORD>(hr), 0, reinterpret_cast<wchar_t*>(&buffer), 0, nullptr);
    if (len > 0 && buffer)
    {
        const int bytes = WideCharToMultiByte(CP_UTF8, 0, buffer, static_cast<int>(len), nullptr, 0, nullptr, nullptr);
        std::string msg(static_cast<std::size_t>(bytes), '\0');
        WideCharToMultiByte(CP_UTF8, 0, buffer, static_cast<int>(len), msg.data(), bytes, nullptr, nullptr);
        while (!msg.empty() && (msg.back() == '\n' || msg.back() == '\r' || msg.back() == ' '))
            msg.pop_back();
        out += ": " + msg;
    }
    if (buffer)
        LocalFree(buffer);
#endif
    return out;
}
}
