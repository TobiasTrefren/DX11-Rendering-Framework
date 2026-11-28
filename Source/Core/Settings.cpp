#include "Settings.h"

#include "Json.h"

#include <cmath>
#include <fstream>
#include <sstream>

namespace Gfx
{
// ---- Enum <-> string ------------------------------------------------------

std::string_view ToString(WindowMode mode) noexcept
{
    switch (mode)
    {
    case WindowMode::BorderlessFullscreen: return "borderless_fullscreen";
    case WindowMode::ExclusiveFullscreen:  return "exclusive_fullscreen";
    case WindowMode::Windowed:             return "windowed";
    case WindowMode::WindowedFixed:        return "windowed_fixed";
    }
    return "borderless_fullscreen";
}

std::optional<WindowMode> ParseWindowMode(std::string_view s) noexcept
{
    if (s == "borderless_fullscreen" || s == "borderless") return WindowMode::BorderlessFullscreen;
    if (s == "exclusive_fullscreen" || s == "fullscreen")  return WindowMode::ExclusiveFullscreen;
    if (s == "windowed")                                    return WindowMode::Windowed;
    if (s == "windowed_fixed")                              return WindowMode::WindowedFixed;
    return std::nullopt;
}

std::string_view ToString(ProjectionType type) noexcept
{
    return type == ProjectionType::Orthographic ? "orthographic" : "perspective";
}

std::optional<ProjectionType> ParseProjectionType(std::string_view s) noexcept
{
    if (s == "perspective")  return ProjectionType::Perspective;
    if (s == "orthographic") return ProjectionType::Orthographic;
    return std::nullopt;
}

namespace
{
    std::string LowerLevelName(LogLevel level)
    {
        switch (level)
        {
        case LogLevel::Trace:    return "trace";
        case LogLevel::Debug:    return "debug";
        case LogLevel::Info:     return "info";
        case LogLevel::Warning:  return "warning";
        case LogLevel::Error:    return "error";
        case LogLevel::Critical: return "critical";
        case LogLevel::Off:      return "off";
        }
        return "info";
    }

    // Typed readers: they leave `out` unchanged (the default) on absence or a
    // type mismatch, and record a warning for mismatches.
    class Reader
    {
    public:
        Reader(const JsonValue* section, std::string_view sectionName, std::vector<std::string>* warnings)
            : m_section(section), m_name(sectionName), m_warnings(warnings) {}

        void Bool(std::string_view key, bool& out) const
        {
            if (const JsonValue* v = Get(key)) { if (auto b = v->GetBool()) out = *b; else Warn(key, "boolean"); }
        }
        void Int(std::string_view key, int& out) const
        {
            if (const JsonValue* v = Get(key))
            {
                const auto n = v->GetNumber();
                if (n && std::isfinite(*n) && std::fabs(*n) < 2.0e9) out = static_cast<int>(std::lround(*n));
                else Warn(key, "integer");
            }
        }
        void Float(std::string_view key, float& out) const
        {
            if (const JsonValue* v = Get(key)) { if (auto n = v->GetNumber()) out = static_cast<float>(*n); else Warn(key, "number"); }
        }
        void String(std::string_view key, std::string& out) const
        {
            if (const JsonValue* v = Get(key)) { if (const std::string* s = v->GetString()) out = *s; else Warn(key, "string"); }
        }
        template <typename T, typename ParseFn>
        void Enum(std::string_view key, T& out, ParseFn parse) const
        {
            std::string text;
            if (!Get(key)) return;
            String(key, text);
            if (auto parsed = parse(text)) out = *parsed;
            else if (!text.empty()) AddWarning(std::format("{}.{}: unknown value \"{}\", using default", m_name, key, text));
        }
        void ColorHex(std::string_view key, Color& out) const
        {
            std::string text;
            if (!Get(key)) return;
            String(key, text);
            if (auto c = Color::FromHex(text)) out = *c;
            else AddWarning(std::format("{}.{}: invalid color \"{}\", using default", m_name, key, text));
        }

    private:
        const JsonValue* Get(std::string_view key) const { return m_section ? m_section->Find(key) : nullptr; }
        void Warn(std::string_view key, std::string_view expected) const
        {
            AddWarning(std::format("{}.{}: expected {}, using default", m_name, key, expected));
        }
        void AddWarning(std::string msg) const { if (m_warnings) m_warnings->push_back(std::move(msg)); }

        const JsonValue* m_section;
        std::string_view m_name;
        std::vector<std::string>* m_warnings;
    };

    template <typename T>
    void ClampField(T& v, T lo, T hi, std::string_view name, std::vector<std::string>* warnings)
    {
        const T clamped = v < lo ? lo : (v > hi ? hi : v);
        if (clamped != v || v != v) // second test catches NaN
        {
            if (warnings) warnings->push_back(std::format("{}: value out of range, clamped to [{}, {}]", name, lo, hi));
            v = (v != v) ? lo : clamped;
        }
    }
}

// ---- Serialization --------------------------------------------------------

std::string Settings::Serialize(const AppSettings& s)
{
    JsonValue root = JsonValue::MakeObject();
    root.Set("version", s.Version);

    JsonValue& w = root.Set("window", JsonValue::MakeObject());
    w.Set("title", s.Window.Title);
    w.Set("mode", ToString(s.Window.Mode));
    w.Set("monitorIndex", s.Window.MonitorIndex);
    w.Set("monitorId", s.Window.MonitorId);
    w.Set("useNativeResolution", s.Window.UseNativeResolution);
    w.Set("width", s.Window.Width);
    w.Set("height", s.Window.Height);
    w.Set("positionX", s.Window.PositionX);
    w.Set("positionY", s.Window.PositionY);
    w.Set("resizable", s.Window.Resizable);
    w.Set("backgroundColor", s.Window.BackgroundColor.ToHex(true));

    JsonValue& r = root.Set("rendering", JsonValue::MakeObject());
    r.Set("vsync", s.Rendering.VSync);
    r.Set("targetFPS", s.Rendering.TargetFPS);
    r.Set("antiAliasing", s.Rendering.AntiAliasing);
    r.Set("msaaSamples", s.Rendering.MsaaSamples);
    r.Set("bufferCount", s.Rendering.BufferCount);
    r.Set("allowTearing", s.Rendering.AllowTearing);

    JsonValue& f = root.Set("font", JsonValue::MakeObject());
    f.Set("family", s.Font.Family);
    f.Set("size", s.Font.Size);
    f.Set("weight", s.Font.Weight);
    f.Set("italic", s.Font.Italic);
    f.Set("antiAliasing", s.Font.AntiAliasing);

    JsonValue& c = root.Set("camera", JsonValue::MakeObject());
    c.Set("fieldOfView", s.Camera.FieldOfView);
    c.Set("nearPlane", s.Camera.NearPlane);
    c.Set("farPlane", s.Camera.FarPlane);
    c.Set("projection", ToString(s.Camera.Projection));
    c.Set("orthographicHeight", s.Camera.OrthographicHeight);

    JsonValue& p = root.Set("performance", JsonValue::MakeObject());
    p.Set("showFPS", s.Performance.ShowFPS);
    p.Set("showFrameTime", s.Performance.ShowFrameTime);
    p.Set("showStatistics", s.Performance.ShowStatistics);
    p.Set("historySize", s.Performance.HistorySize);

    JsonValue& l = root.Set("logging", JsonValue::MakeObject());
    l.Set("enabled", s.Logging.Enabled);
    l.Set("level", LowerLevelName(s.Logging.Level));
    l.Set("writeToFile", s.Logging.WriteToFile);

    return root.Serialize(2);
}

std::optional<AppSettings> Settings::Deserialize(std::string_view json, std::vector<std::string>* warnings)
{
    JsonValue::ParseError error;
    const std::optional<JsonValue> root = JsonValue::Parse(json, &error);
    if (!root)
    {
        if (warnings) warnings->push_back(std::format("JSON parse error at {}:{}: {}", error.Line, error.Column, error.Message));
        return std::nullopt;
    }
    if (!root->IsObject())
    {
        if (warnings) warnings->push_back("settings root must be a JSON object");
        return std::nullopt;
    }

    AppSettings s; // defaults for everything missing

    // ---- Versioning. To add a migration for version N+1, transform the
    // JsonValue for files with version <= N here, before the field readers.
    int version = 0;
    Reader(&*root, "root", warnings).Int("version", version);
    if (version <= 0)
    {
        if (warnings) warnings->push_back("missing or invalid \"version\", assuming current version");
    }
    else if (version > AppSettings::kCurrentVersion)
    {
        if (warnings)
            warnings->push_back(std::format("settings version {} is newer than supported version {}; unknown fields are ignored",
                                            version, AppSettings::kCurrentVersion));
    }
    s.Version = AppSettings::kCurrentVersion;

    const Reader w(root->Find("window"), "window", warnings);
    w.String("title", s.Window.Title);
    w.Enum("mode", s.Window.Mode, ParseWindowMode);
    w.Int("monitorIndex", s.Window.MonitorIndex);
    w.String("monitorId", s.Window.MonitorId);
    w.Bool("useNativeResolution", s.Window.UseNativeResolution);
    w.Int("width", s.Window.Width);
    w.Int("height", s.Window.Height);
    w.Int("positionX", s.Window.PositionX);
    w.Int("positionY", s.Window.PositionY);
    w.Bool("resizable", s.Window.Resizable);
    w.ColorHex("backgroundColor", s.Window.BackgroundColor);
    // "windowed" + resizable:false is the fixed-size window mode.
    if (s.Window.Mode == WindowMode::Windowed && !s.Window.Resizable)
        s.Window.Mode = WindowMode::WindowedFixed;

    const Reader r(root->Find("rendering"), "rendering", warnings);
    r.Bool("vsync", s.Rendering.VSync);
    r.Int("targetFPS", s.Rendering.TargetFPS);
    r.Bool("antiAliasing", s.Rendering.AntiAliasing);
    r.Int("msaaSamples", s.Rendering.MsaaSamples);
    r.Int("bufferCount", s.Rendering.BufferCount);
    r.Bool("allowTearing", s.Rendering.AllowTearing);

    const Reader f(root->Find("font"), "font", warnings);
    f.String("family", s.Font.Family);
    f.Float("size", s.Font.Size);
    f.Int("weight", s.Font.Weight);
    f.Bool("italic", s.Font.Italic);
    f.Bool("antiAliasing", s.Font.AntiAliasing);

    const Reader c(root->Find("camera"), "camera", warnings);
    c.Float("fieldOfView", s.Camera.FieldOfView);
    c.Float("nearPlane", s.Camera.NearPlane);
    c.Float("farPlane", s.Camera.FarPlane);
    c.Enum("projection", s.Camera.Projection, ParseProjectionType);
    c.Float("orthographicHeight", s.Camera.OrthographicHeight);

    const Reader p(root->Find("performance"), "performance", warnings);
    p.Bool("showFPS", s.Performance.ShowFPS);
    p.Bool("showFrameTime", s.Performance.ShowFrameTime);
    p.Bool("showStatistics", s.Performance.ShowStatistics);
    p.Int("historySize", s.Performance.HistorySize);

    const Reader l(root->Find("logging"), "logging", warnings);
    l.Bool("enabled", s.Logging.Enabled);
    l.Enum("level", s.Logging.Level, Logger::ParseLevel);
    l.Bool("writeToFile", s.Logging.WriteToFile);

    return Validate(s, warnings);
}

AppSettings Settings::Validate(const AppSettings& in, std::vector<std::string>* warnings)
{
    AppSettings s = in;
    s.Version = AppSettings::kCurrentVersion;

    if (s.Window.Title.empty()) s.Window.Title = WindowSettings{}.Title;
    ClampField(s.Window.MonitorIndex, 0, 63, "window.monitorIndex", warnings);
    ClampField(s.Window.Width, 320, 16384, "window.width", warnings);
    ClampField(s.Window.Height, 240, 16384, "window.height", warnings);
    ClampField(s.Window.PositionX, -32768, 32767, "window.positionX", warnings);
    ClampField(s.Window.PositionY, -32768, 32767, "window.positionY", warnings);
    // Keep Mode and Resizable consistent (Mode is authoritative).
    if (s.Window.Mode == WindowMode::Windowed)      s.Window.Resizable = true;
    if (s.Window.Mode == WindowMode::WindowedFixed) s.Window.Resizable = false;
    s.Window.BackgroundColor = s.Window.BackgroundColor.Clamped();

    if (s.Rendering.TargetFPS != 0)
        ClampField(s.Rendering.TargetFPS, 10, 1000, "rendering.targetFPS", warnings);
    else if (s.Rendering.TargetFPS < 0)
        s.Rendering.TargetFPS = 0;
    ClampField(s.Rendering.BufferCount, 2, 4, "rendering.bufferCount", warnings);
    if (s.Rendering.MsaaSamples != 2 && s.Rendering.MsaaSamples != 4 && s.Rendering.MsaaSamples != 8)
    {
        if (warnings) warnings->push_back("rendering.msaaSamples: must be 2, 4 or 8, using 4");
        s.Rendering.MsaaSamples = 4;
    }

    if (s.Font.Family.empty()) s.Font.Family = FontSettings{}.Family;
    ClampField(s.Font.Size, 4.0f, 400.0f, "font.size", warnings);
    ClampField(s.Font.Weight, 100, 950, "font.weight", warnings);

    ClampField(s.Camera.FieldOfView, 10.0f, 170.0f, "camera.fieldOfView", warnings);
    ClampField(s.Camera.NearPlane, 1e-4f, 1e6f, "camera.nearPlane", warnings);
    if (!(s.Camera.FarPlane > s.Camera.NearPlane))
    {
        if (warnings) warnings->push_back("camera.farPlane: must be greater than nearPlane, adjusted");
        s.Camera.FarPlane = s.Camera.NearPlane * 10000.0f;
    }
    ClampField(s.Camera.OrthographicHeight, 1e-3f, 1e6f, "camera.orthographicHeight", warnings);

    ClampField(s.Performance.HistorySize, 16, 4096, "performance.historySize", warnings);
    return s;
}

SettingsChange Settings::Diff(const AppSettings& a, const AppSettings& b) noexcept
{
    SettingsChange c = SettingsChange::None;
    const WindowSettings& wa = a.Window;
    const WindowSettings& wb = b.Window;
    if (wa.Title != wb.Title) c |= SettingsChange::WindowTitle;
    if (wa.Mode != wb.Mode || wa.MonitorIndex != wb.MonitorIndex || wa.MonitorId != wb.MonitorId ||
        wa.UseNativeResolution != wb.UseNativeResolution || wa.Width != wb.Width || wa.Height != wb.Height ||
        wa.PositionX != wb.PositionX || wa.PositionY != wb.PositionY || wa.Resizable != wb.Resizable)
        c |= SettingsChange::WindowLayout;
    if (wa.BackgroundColor != wb.BackgroundColor) c |= SettingsChange::BackgroundColor;

    const RenderingSettings& ra = a.Rendering;
    const RenderingSettings& rb = b.Rendering;
    if (ra.VSync != rb.VSync || ra.TargetFPS != rb.TargetFPS) c |= SettingsChange::Presentation;
    if (ra.AntiAliasing != rb.AntiAliasing || ra.MsaaSamples != rb.MsaaSamples) c |= SettingsChange::AntiAliasing;
    if (ra.BufferCount != rb.BufferCount || ra.AllowTearing != rb.AllowTearing) c |= SettingsChange::SwapChain;

    if (!(a.Font == b.Font))               c |= SettingsChange::Font;
    if (!(a.Camera == b.Camera))           c |= SettingsChange::Camera;
    if (!(a.Performance == b.Performance)) c |= SettingsChange::Performance;
    if (!(a.Logging == b.Logging))         c |= SettingsChange::Logging;
    return c;
}

// ---- Instance -------------------------------------------------------------

Settings::Settings(std::filesystem::path filePath) : m_filePath(std::move(filePath)) {}

bool Settings::LoadSettings()
{
    std::ifstream file(m_filePath, std::ios::binary);
    if (!file)
    {
        LOG_INFO("Settings file \"{}\" not found; writing defaults", m_filePath.string());
        SaveSettings();
        return false;
    }
    std::stringstream buffer;
    buffer << file.rdbuf();

    std::vector<std::string> warnings;
    const std::optional<AppSettings> loaded = Deserialize(buffer.str(), &warnings);
    for (const std::string& w : warnings)
        LOG_WARNING("Settings: {}", w);
    if (!loaded)
    {
        LOG_ERROR("Settings file \"{}\" is invalid; using current values", m_filePath.string());
        return false;
    }
    ApplySettings(*loaded);
    LOG_INFO("Settings loaded from \"{}\"", m_filePath.string());
    return true;
}

bool Settings::SaveSettings() const
{
    if (m_filePath.empty())
        return false;
    std::error_code ec;
    if (m_filePath.has_parent_path())
        std::filesystem::create_directories(m_filePath.parent_path(), ec);

    std::filesystem::path temp = m_filePath;
    temp += ".tmp";
    {
        std::ofstream out(temp, std::ios::binary | std::ios::trunc);
        if (!out)
        {
            LOG_ERROR("Cannot write settings to \"{}\"", temp.string());
            return false;
        }
        const std::string text = Serialize(m_settings);
        out.write(text.data(), static_cast<std::streamsize>(text.size()));
        if (!out)
            return false;
    }
    std::filesystem::rename(temp, m_filePath, ec);
    if (ec)
    {
        LOG_ERROR("Cannot replace settings file \"{}\": {}", m_filePath.string(), ec.message());
        std::filesystem::remove(temp, ec);
        return false;
    }
    return true;
}

SettingsChange Settings::ApplySettings(const AppSettings& settings)
{
    std::vector<std::string> warnings;
    const AppSettings validated = Validate(settings, &warnings);
    for (const std::string& w : warnings)
        LOG_WARNING("Settings: {}", w);

    const SettingsChange changed = Diff(m_settings, validated);
    if (!Any(changed))
        return changed;
    m_settings = validated;

    // Iterate over a snapshot so listeners may (un)subscribe or apply further
    // changes re-entrantly; nested changes notify on their own.
    const std::vector<Subscription> snapshot = m_listeners;
    for (const Subscription& sub : snapshot)
        if (Any(sub.Mask & changed))
            sub.Callback(m_settings, changed);
    return changed;
}

SettingsChange Settings::ResetSettings()
{
    AppSettings defaults;
    // Keep the monitor so a reset doesn't jump to a different screen.
    defaults.Window.MonitorIndex = m_settings.Window.MonitorIndex;
    defaults.Window.MonitorId    = m_settings.Window.MonitorId;
    return ApplySettings(defaults);
}

SettingsChange Settings::Update(const std::function<void(AppSettings&)>& mutate)
{
    AppSettings copy = m_settings;
    mutate(copy);
    return ApplySettings(copy);
}

SettingsChange Settings::SetMonitor(int index, std::string_view stableId)
{
    return Update([&](AppSettings& s) { s.Window.MonitorIndex = index; s.Window.MonitorId = std::string(stableId); });
}

SettingsChange Settings::SetWindowMode(WindowMode mode)
{
    return Update([&](AppSettings& s) { s.Window.Mode = mode; });
}

SettingsChange Settings::SetResolution(int width, int height)
{
    return Update([&](AppSettings& s) {
        s.Window.Width = width;
        s.Window.Height = height;
        s.Window.UseNativeResolution = false;
    });
}

SettingsChange Settings::SetVSync(bool enabled)
{
    return Update([&](AppSettings& s) { s.Rendering.VSync = enabled; });
}

SettingsChange Settings::SetTargetFPS(int fps)
{
    return Update([&](AppSettings& s) { s.Rendering.TargetFPS = fps; });
}

SettingsChange Settings::SetAntiAliasing(bool enabled)
{
    return Update([&](AppSettings& s) { s.Rendering.AntiAliasing = enabled; });
}

SettingsChange Settings::SetFont(const FontSettings& font)
{
    return Update([&](AppSettings& s) { s.Font = font; });
}

SettingsChange Settings::SetBackgroundColor(const Color& color)
{
    return Update([&](AppSettings& s) { s.Window.BackgroundColor = color; });
}

Settings::ListenerId Settings::Subscribe(SettingsChange mask, Listener listener)
{
    const ListenerId id = m_nextId++;
    m_listeners.push_back({ id, mask, std::move(listener) });
    return id;
}

void Settings::Unsubscribe(ListenerId id)
{
    std::erase_if(m_listeners, [id](const Subscription& s) { return s.Id == id; });
}
}
