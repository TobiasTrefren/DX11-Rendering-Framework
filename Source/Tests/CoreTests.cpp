// CoreTests.cpp: Json, Settings and Logger.

#include "TestFramework.h"

#include "../Core/Json.h"
#include "../Core/Logger.h"
#include "../Core/Settings.h"

#include <cmath>
#include <cstdint>
#include <limits>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

using namespace Gfx;

namespace
{
    std::optional<JsonValue> ParseOk(std::string_view text)
    {
        return JsonValue::Parse(text);
    }

    bool Rejects(std::string_view text, JsonValue::ParseError* outError = nullptr)
    {
        JsonValue::ParseError error;
        const bool rejected = !JsonValue::Parse(text, &error).has_value();
        if (outError) *outError = error;
        return rejected && !error.Message.empty() && error.Line >= 1 && error.Column >= 1;
    }

    std::string ReadFile(const std::filesystem::path& p)
    {
        std::ifstream in(p, std::ios::binary);
        std::stringstream ss;
        ss << in.rdbuf();
        return ss.str();
    }

    void WriteFile(const std::filesystem::path& p, std::string_view text)
    {
        std::ofstream out(p, std::ios::binary | std::ios::trunc);
        out.write(text.data(), static_cast<std::streamsize>(text.size()));
    }

    std::filesystem::path MakeTempDir(std::string_view name)
    {
        std::filesystem::path dir = std::filesystem::temp_directory_path() / std::string(name);
        std::error_code ec;
        std::filesystem::remove_all(dir, ec);
        std::filesystem::create_directories(dir, ec);
        return dir;
    }

    bool Contains(std::string_view haystack, std::string_view needle) { return haystack.find(needle) != std::string_view::npos; }

    bool AnyWarningContains(const std::vector<std::string>& warnings, std::string_view needle)
    {
        for (const std::string& w : warnings)
            if (Contains(w, needle)) return true;
        return false;
    }

    // Restores the configuration TestMain.cpp sets up.
    void RestoreTestLogger()
    {
        Logger::SetSink(nullptr);
        LoggerConfig log;
        log.Level = LogLevel::Warning;
        log.DebugOutput = false;
        log.StdErrOutput = false;
        log.WriteToFile = false;
        Logger::Configure(log);
    }

    constexpr std::string_view kSampleConfig =
        R"({"version":1,"window":{"title":"DirectX Application","mode":"borderless_fullscreen","monitorIndex":0,"monitorId":"","useNativeResolution":true,"width":1920,"height":1080,"positionX":0,"positionY":0,"resizable":true,"backgroundColor":"#000000FF"},"rendering":{"vsync":false,"targetFPS":240,"antiAliasing":true,"bufferCount":2,"allowTearing":true},"font":{"family":"Segoe UI","size":14,"weight":400,"italic":false,"antiAliasing":true},"camera":{"fieldOfView":90.0,"nearPlane":0.1,"farPlane":1000.0,"projection":"perspective"},"performance":{"showFPS":false,"showFrameTime":false,"showStatistics":false,"historySize":240},"logging":{"enabled":true,"level":"info","writeToFile":false}})";

    AppSettings NonDefaultSettings()
    {
        AppSettings s;
        s.Window.Title = "Test \"Window\" \xC3\xA9";
        s.Window.Mode = WindowMode::WindowedFixed;
        s.Window.MonitorIndex = 2;
        s.Window.MonitorId = "\\\\?\\DISPLAY#ABC#1";
        s.Window.UseNativeResolution = false;
        s.Window.Width = 1280;
        s.Window.Height = 720;
        s.Window.PositionX = -100;
        s.Window.PositionY = 50;
        s.Window.Resizable = false;
        s.Window.BackgroundColor = Color::FromRGBA8(0x12, 0x34, 0x56, 0x78);
        s.Rendering.VSync = true;
        s.Rendering.TargetFPS = 144;
        s.Rendering.AntiAliasing = false;
        s.Rendering.MsaaSamples = 8;
        s.Rendering.BufferCount = 3;
        s.Rendering.AllowTearing = false;
        s.Font.Family = "Consolas";
        s.Font.Size = 18.5f;
        s.Font.Weight = 700;
        s.Font.Italic = true;
        s.Font.AntiAliasing = false;
        s.Camera.FieldOfView = 75.0f;
        s.Camera.NearPlane = 0.25f;
        s.Camera.FarPlane = 5000.0f;
        s.Camera.Projection = ProjectionType::Orthographic;
        s.Camera.OrthographicHeight = 42.5f;
        s.Performance.ShowFPS = true;
        s.Performance.ShowFrameTime = true;
        s.Performance.ShowStatistics = true;
        s.Performance.HistorySize = 500;
        s.Logging.Enabled = false;
        s.Logging.Level = LogLevel::Debug;
        s.Logging.WriteToFile = true;
        return s;
    }
}

// ============================================================================
// Json
// ============================================================================

TEST_CASE("Json: parse scalars and types")
{
    auto v = ParseOk("null");
    CHECK(v && v->IsNull());
    v = ParseOk("true");
    CHECK(v && v->GetBool() == true);
    v = ParseOk("false");
    CHECK(v && v->GetBool() == false);
    v = ParseOk("  \"hi\"  ");
    CHECK(v && v->GetString() && *v->GetString() == "hi");
    v = ParseOk("42");
    CHECK(v && v->GetNumber() == 42.0);
    // Typed accessors return nullopt/nullptr on mismatch.
    CHECK(v && !v->GetBool() && !v->GetString() && !v->GetArray() && !v->GetObject());
    CHECK(v && v->Find("x") == nullptr);
}

TEST_CASE("Json: numbers")
{
    auto n = [](std::string_view s) { auto v = JsonValue::Parse(s); return v ? v->GetNumber() : std::nullopt; };
    CHECK(n("-17") == -17.0);
    CHECK(n("0") == 0.0);
    CHECK(n("-0") == 0.0);
    CHECK(n("3.25") == 3.25);
    CHECK(n("1e3") == 1000.0);
    CHECK(n("1E+2") == 100.0);
    CHECK(n("-2.5e-2") && std::fabs(*n("-2.5e-2") + 0.025) < 1e-15);
    CHECK(n("123456789012") == 123456789012.0);

    // Invalid number syntax (RFC 8259).
    CHECK(Rejects("01"));
    CHECK(Rejects("+1"));
    CHECK(Rejects(".5"));
    CHECK(Rejects("1."));
    CHECK(Rejects("1e"));
    CHECK(Rejects("-"));
    CHECK(Rejects("0x10"));

    // Integers serialize without ".0"; fractions keep their digits.
    CHECK(JsonValue(3.0).Serialize(0) == "3");
    CHECK(JsonValue(-12).Serialize(0) == "-12");
    CHECK(JsonValue(1920).Serialize(0) == "1920");
    CHECK(JsonValue(0.5).Serialize(0) == "0.5");
    const auto back = JsonValue::Parse(JsonValue(0.1).Serialize(0));
    CHECK(back && back->GetNumber() == 0.1); // exact round trip
}

TEST_CASE("Json: NaN and infinity serialize as null")
{
    CHECK(JsonValue(std::numeric_limits<double>::quiet_NaN()).Serialize(0) == "null");
    CHECK(JsonValue(std::numeric_limits<double>::infinity()).Serialize(0) == "null");
    JsonValue obj = JsonValue::MakeObject();
    obj.Set("x", std::numeric_limits<double>::quiet_NaN());
    const auto reparsed = JsonValue::Parse(obj.Serialize());
    CHECK(reparsed.has_value());
    CHECK(reparsed && reparsed->Find("x") && reparsed->Find("x")->IsNull());
}

TEST_CASE("Json: nested objects/arrays and round trip")
{
    const std::string_view text = R"({
        "name": "test",
        "list": [1, 2.5, -3, true, false, null, "s", [], {}],
        "nested": { "a": { "b": [ { "c": "deep" } ] } },
        "empty": ""
    })";
    const auto v = JsonValue::Parse(text);
    CHECK(v.has_value());
    if (!v) return;
    CHECK(v->IsObject());
    CHECK(v->GetObject()->size() == 4);
    CHECK(v->GetObject()->at(0).first == "name"); // insertion order preserved
    CHECK(v->GetObject()->at(3).first == "empty");
    const JsonValue* list = v->Find("list");
    CHECK(list && list->IsArray() && list->GetArray()->size() == 9);
    if (list && list->GetArray() && list->GetArray()->size() == 9)
    {
        const auto& arr = *list->GetArray();
        CHECK(arr[1].GetNumber() == 2.5);
        CHECK(arr[3].GetBool() == true);
        CHECK(arr[5].IsNull());
        CHECK(arr[7].IsArray() && arr[7].GetArray()->empty());
        CHECK(arr[8].IsObject() && arr[8].GetObject()->empty());
    }
    const JsonValue* c = v->Find("nested") ? v->Find("nested")->Find("a") : nullptr;
    c = c ? c->Find("b") : nullptr;
    CHECK(c && c->IsArray() && c->GetArray()->size() == 1);
    if (c && c->GetArray() && !c->GetArray()->empty())
    {
        const JsonValue* deep = c->GetArray()->front().Find("c");
        CHECK(deep && deep->GetString() && *deep->GetString() == "deep");
    }

    // Round trip: pretty and compact forms re-parse to the same document.
    const std::string pretty = v->Serialize(2);
    const std::string compact = v->Serialize(0);
    CHECK(Contains(pretty, "\n"));
    CHECK(!Contains(compact, "\n"));
    const auto p2 = JsonValue::Parse(pretty);
    const auto c2 = JsonValue::Parse(compact);
    CHECK(p2 && c2);
    if (p2 && c2)
    {
        CHECK(p2->Serialize(0) == compact);
        CHECK(c2->Serialize(0) == compact);
        CHECK(c2->Serialize(2) == pretty);
    }
    CHECK(compact == R"({"name":"test","list":[1,2.5,-3,true,false,null,"s",[],{}],"nested":{"a":{"b":[{"c":"deep"}]}},"empty":""})");
}

TEST_CASE("Json: string escapes, \\u and surrogate pairs -> UTF-8")
{
    auto str = [](std::string_view s) -> std::string {
        auto v = JsonValue::Parse(s);
        return v && v->GetString() ? *v->GetString() : std::string("<fail>");
    };
    CHECK(str(R"("a\"b\\c\/d")") == "a\"b\\c/d");
    CHECK(str(R"("\b\f\n\r\t")") == "\b\f\n\r\t");
    CHECK(str(R"("A")") == "A");
    CHECK(str(R"("é")") == "\xC3\xA9");             // 2-byte UTF-8
    CHECK(str(R"("€")") == "\xE2\x82\xAC");         // 3-byte (euro sign)
    CHECK(str(R"("😀")") == "\xF0\x9F\x98\x80"); // surrogate pair -> 4-byte
    CHECK(str(R"("😀")") == "\xF0\x9F\x98\x80"); // lowercase hex
    CHECK(str("\"\xE6\x97\xA5\"") == "\xE6\x97\xA5");    // raw UTF-8 passes through
    const std::string withNul = str(R"("a\u0000b")");
    CHECK(withNul.size() == 3 && withNul[1] == '\0');

    // Serialization escapes quotes, backslashes and control characters, and round-trips.
    const std::string original = "q\"b\\n\n\t\x01 \xC3\xA9";
    const std::string serialized = JsonValue(original).Serialize(0);
    CHECK(!Contains(serialized, "\n"));
    CHECK(!Contains(serialized, "\x01"));
    CHECK(str(serialized) == original);
}

TEST_CASE("Json: invalid inputs are rejected with line/column")
{
    JsonValue::ParseError err;
    CHECK(Rejects("{\n  \"a\": 1,\n}", &err)); // trailing comma
    CHECK(err.Line == 3);
    CHECK(Rejects("[1, 2,]"));
    CHECK(Rejects("\"abc", &err));             // unterminated string
    CHECK(err.Line == 1);
    CHECK(Rejects("{\"a\": \"abc}"));
    CHECK(Rejects(R"("\q")"));                 // bad escape
    CHECK(Rejects(R"("\u12")"));               // short \u
    CHECK(Rejects(R"("\uZZZZ")"));
    CHECK(Rejects(R"("\uD83D")"));             // lone high surrogate
    CHECK(Rejects(R"("\uD83Dx")"));
    CHECK(Rejects(R"("\uD83DA")"));       // high surrogate + non-low
    CHECK(Rejects(R"("\uDE00")"));             // lone low surrogate
    CHECK(Rejects("x{}"));                     // leading garbage
    CHECK(Rejects("{} x", &err));              // trailing garbage
    CHECK(err.Line == 1 && err.Column >= 4);
    CHECK(Rejects("{}{}"));
    CHECK(Rejects("NaN"));
    CHECK(Rejects("nan"));
    CHECK(Rejects("Infinity"));
    CHECK(Rejects("-Infinity"));
    CHECK(Rejects("[NaN]"));
    CHECK(Rejects("tru"));
    CHECK(Rejects("nul"));
    CHECK(Rejects("True"));
    CHECK(Rejects(""));
    CHECK(Rejects("   \n "));
    CHECK(Rejects("{\"a\" 1}"));               // missing colon
    CHECK(Rejects("{a: 1}"));                  // unquoted key
    CHECK(Rejects("{'a': 1}"));
    CHECK(Rejects("[1 2]"));
    CHECK(Rejects("\"tab\there\""));           // raw control character
    CHECK(Rejects("[1, // comment\n 2]"));

    // Error position on a later line.
    CHECK(Rejects("[\n1,\n2,\n@]", &err));
    CHECK(err.Line == 4);
    CHECK(err.Column == 1);
}

TEST_CASE("Json: depth limit")
{
    const std::string ok = std::string(20, '[') + std::string(20, ']');
    CHECK(JsonValue::Parse(ok).has_value());
    // Very deep nesting is rejected instead of overflowing the stack.
    const std::string deep = std::string(100000, '[') + std::string(100000, ']');
    JsonValue::ParseError err;
    CHECK(!JsonValue::Parse(deep, &err).has_value());
    CHECK(!err.Message.empty());
    const std::string deepObj = [] {
        std::string s;
        for (int i = 0; i < 5000; ++i) s += "{\"a\":";
        s += "1";
        s += std::string(5000, '}');
        return s;
    }();
    CHECK(!JsonValue::Parse(deepObj).has_value());
}

TEST_CASE("Json: UTF-8 BOM accepted")
{
    const auto v = JsonValue::Parse("\xEF\xBB\xBF{\"a\": 1}");
    CHECK(v.has_value());
    CHECK(v && v->Find("a") && v->Find("a")->GetNumber() == 1.0);
}

TEST_CASE("Json: Find/Set/Push semantics")
{
    JsonValue v; // null
    CHECK(v.IsNull());
    CHECK(v.Find("a") == nullptr);
    v.Set("a", 1);
    CHECK(v.IsObject());
    v.Set("b", "two");
    v.Set("c", true);
    JsonValue& replaced = v.Set("a", 10); // replace keeps position
    CHECK(replaced.GetNumber() == 10.0);
    CHECK(v.GetObject()->size() == 3);
    CHECK(v.GetObject()->front().first == "a");
    CHECK(v.Find("a") && v.Find("a")->GetNumber() == 10.0);
    CHECK(v.Find("missing") == nullptr);
    CHECK(v.Serialize(0) == R"({"a":10,"b":"two","c":true})");

    // Set returns a reference to the stored member: nested building works.
    JsonValue& child = v.Set("child", JsonValue::MakeObject());
    child.Set("x", 1.5);
    CHECK(v.Find("child") && v.Find("child")->Find("x") && v.Find("child")->Find("x")->GetNumber() == 1.5);

    JsonValue arr; // null -> array
    arr.Push(1);
    arr.Push("s");
    JsonValue& pushed = arr.Push(JsonValue::MakeArray());
    pushed.Push(nullptr);
    CHECK(arr.IsArray());
    CHECK(arr.GetArray()->size() == 3);
    CHECK(arr.Serialize(0) == R"([1,"s",[null]])");
    CHECK(arr.Find("a") == nullptr); // Find on a non-object

    // Mutable accessors.
    if (JsonValue::Array* a = arr.GetArray())
        a->clear();
    CHECK(arr.Serialize(0) == "[]");
    CHECK(JsonValue::MakeObject().Serialize(0) == "{}");
}

// ============================================================================
// Settings
// ============================================================================

TEST_CASE("Settings: Serialize -> Deserialize round trip")
{
    const AppSettings original = NonDefaultSettings();
    CHECK(!(original == AppSettings{}));
    CHECK(Settings::Validate(original) == original); // all values are valid

    std::vector<std::string> warnings;
    const auto parsed = Settings::Deserialize(Settings::Serialize(original), &warnings);
    CHECK(parsed.has_value());
    CHECK(warnings.empty());
    CHECK(parsed && *parsed == original);
    if (parsed)
    {
        CHECK(parsed->Window == original.Window);
        CHECK(parsed->Rendering == original.Rendering);
        CHECK(parsed->Font == original.Font);
        CHECK(parsed->Camera == original.Camera);
        CHECK(parsed->Performance == original.Performance);
        CHECK(parsed->Logging == original.Logging);
    }

    // Defaults round-trip too.
    const auto defaults = Settings::Deserialize(Settings::Serialize(AppSettings{}));
    CHECK(defaults && *defaults == AppSettings{});
}

TEST_CASE("Settings: sample configuration parses to the defaults")
{
    std::vector<std::string> warnings;
    const auto parsed = Settings::Deserialize(kSampleConfig, &warnings);
    CHECK(parsed.has_value());
    CHECK(warnings.empty());
    CHECK(parsed && *parsed == AppSettings{});
    if (parsed)
    {
        CHECK(parsed->Window.Mode == WindowMode::BorderlessFullscreen);
        CHECK(parsed->Window.Title == "DirectX Application");
        CHECK(parsed->Window.BackgroundColor == Colors::Black);
        CHECK(parsed->Rendering.TargetFPS == 240);
        CHECK(parsed->Rendering.MsaaSamples == 4); // not in the file: default
        CHECK(parsed->Camera.FieldOfView == 90.0f);
        CHECK(parsed->Camera.Projection == ProjectionType::Perspective);
        CHECK(parsed->Performance.HistorySize == 240);
        CHECK(parsed->Logging.Level == LogLevel::Info);
    }
}

TEST_CASE("Settings: missing fields keep defaults")
{
    std::vector<std::string> warnings;
    auto parsed = Settings::Deserialize(R"({"version":1,"rendering":{"vsync":true}})", &warnings);
    CHECK(parsed.has_value());
    CHECK(warnings.empty());
    if (parsed)
    {
        AppSettings expected;
        expected.Rendering.VSync = true;
        CHECK(*parsed == expected);
    }
    parsed = Settings::Deserialize("{\"version\":1}", &warnings);
    CHECK(parsed && *parsed == AppSettings{});

    // Missing version: still parses, with a warning.
    warnings.clear();
    parsed = Settings::Deserialize("{}", &warnings);
    CHECK(parsed && *parsed == AppSettings{});
    CHECK(!warnings.empty());
}

TEST_CASE("Settings: wrong types warn and keep defaults")
{
    std::vector<std::string> warnings;
    const auto parsed = Settings::Deserialize(
        R"({"version":1,
            "window":{"width":"big","title":42,"resizable":"no"},
            "rendering":{"vsync":"yes","targetFPS":true},
            "font":{"size":"large","italic":1},
            "camera":{"fieldOfView":null},
            "performance":{"historySize":[1]},
            "logging":{"enabled":"true"}})",
        &warnings);
    CHECK(parsed.has_value());
    CHECK(parsed && *parsed == AppSettings{});
    CHECK(warnings.size() >= 10);
    CHECK(AnyWarningContains(warnings, "width"));
    CHECK(AnyWarningContains(warnings, "vsync"));
    CHECK(AnyWarningContains(warnings, "size"));
    CHECK(AnyWarningContains(warnings, "historySize"));

    // A section of the wrong type is ignored without crashing.
    const auto wrongSection = Settings::Deserialize(R"({"version":1,"window":[1,2],"font":"x"})");
    CHECK(wrongSection && *wrongSection == AppSettings{});
}

TEST_CASE("Settings: unknown enum strings and invalid colors warn")
{
    std::vector<std::string> warnings;
    auto parsed = Settings::Deserialize(R"({"version":1,"window":{"mode":"floating"}})", &warnings);
    CHECK(parsed && parsed->Window.Mode == WindowMode::BorderlessFullscreen);
    CHECK(AnyWarningContains(warnings, "floating"));

    warnings.clear();
    parsed = Settings::Deserialize(R"({"version":1,"camera":{"projection":"fisheye"}})", &warnings);
    CHECK(parsed && parsed->Camera.Projection == ProjectionType::Perspective);
    CHECK(AnyWarningContains(warnings, "fisheye"));

    warnings.clear();
    parsed = Settings::Deserialize(R"({"version":1,"logging":{"level":"verbose"}})", &warnings);
    CHECK(parsed && parsed->Logging.Level == LogLevel::Info);
    CHECK(AnyWarningContains(warnings, "verbose"));

    warnings.clear();
    parsed = Settings::Deserialize(R"({"version":1,"window":{"backgroundColor":"#GGHHII"}})", &warnings);
    CHECK(parsed && parsed->Window.BackgroundColor == Colors::Black);
    CHECK(!warnings.empty());

    warnings.clear();
    parsed = Settings::Deserialize(R"({"version":1,"window":{"backgroundColor":"#FF000080"}})", &warnings);
    CHECK(warnings.empty());
    CHECK(parsed && parsed->Window.BackgroundColor == Color::FromHexValue(0xFF000080));

    // Valid enum strings and level names.
    warnings.clear();
    parsed = Settings::Deserialize(
        R"({"version":1,"window":{"mode":"exclusive_fullscreen"},"camera":{"projection":"orthographic"},"logging":{"level":"error"}})",
        &warnings);
    CHECK(warnings.empty());
    CHECK(parsed && parsed->Window.Mode == WindowMode::ExclusiveFullscreen);
    CHECK(parsed && parsed->Camera.Projection == ProjectionType::Orthographic);
    CHECK(parsed && parsed->Logging.Level == LogLevel::Error);

    // Enum helpers round-trip.
    for (WindowMode m : { WindowMode::BorderlessFullscreen, WindowMode::ExclusiveFullscreen, WindowMode::Windowed,
                          WindowMode::WindowedFixed })
        CHECK(ParseWindowMode(ToString(m)) == m);
    for (ProjectionType p : { ProjectionType::Perspective, ProjectionType::Orthographic })
        CHECK(ParseProjectionType(ToString(p)) == p);
    CHECK(!ParseWindowMode("nope").has_value());
    CHECK(!ParseProjectionType("").has_value());
}

TEST_CASE("Settings: Validate clamps out-of-range values with warnings")
{
    AppSettings s;
    s.Window.Width = 100;
    s.Window.Height = 100000;
    s.Window.MonitorIndex = -3;
    s.Rendering.TargetFPS = 5;
    s.Rendering.BufferCount = 9;
    s.Rendering.MsaaSamples = 3;
    s.Font.Size = 1000.0f;
    s.Font.Weight = 50;
    s.Camera.FieldOfView = 500.0f;
    s.Performance.HistorySize = 1;
    std::vector<std::string> warnings;
    const AppSettings v = Settings::Validate(s, &warnings);
    CHECK(v.Window.Width == 320);
    CHECK(v.Window.Height == 16384);
    CHECK(v.Window.MonitorIndex == 0);
    CHECK(v.Rendering.TargetFPS == 10);
    CHECK(v.Rendering.BufferCount == 4);
    CHECK(v.Rendering.MsaaSamples == 4);
    CHECK(v.Font.Size == 400.0f);
    CHECK(v.Font.Weight == 100);
    CHECK(v.Camera.FieldOfView == 170.0f);
    CHECK(v.Performance.HistorySize == 16);
    CHECK(warnings.size() >= 10);

    // TargetFPS 0 means unlimited: valid, no warning.
    AppSettings unlimited;
    unlimited.Rendering.TargetFPS = 0;
    warnings.clear();
    CHECK(Settings::Validate(unlimited, &warnings).Rendering.TargetFPS == 0);
    CHECK(warnings.empty());

    // NaN floats are corrected.
    AppSettings nan;
    nan.Font.Size = std::numeric_limits<float>::quiet_NaN();
    nan.Camera.NearPlane = std::numeric_limits<float>::quiet_NaN();
    const AppSettings nv = Settings::Validate(nan);
    CHECK(std::isfinite(nv.Font.Size) && nv.Font.Size >= 4.0f);
    CHECK(std::isfinite(nv.Camera.NearPlane) && nv.Camera.NearPlane > 0.0f);
    CHECK(nv.Camera.FarPlane > nv.Camera.NearPlane);

    // Defaults are valid: no warnings, unchanged.
    warnings.clear();
    CHECK(Settings::Validate(AppSettings{}, &warnings) == AppSettings{});
    CHECK(warnings.empty());

    // Clamping also happens through Deserialize.
    warnings.clear();
    const auto parsed = Settings::Deserialize(R"({"version":1,"window":{"width":10},"rendering":{"bufferCount":1}})", &warnings);
    CHECK(parsed && parsed->Window.Width == 320 && parsed->Rendering.BufferCount == 2);
    CHECK(warnings.size() >= 2);
}

TEST_CASE("Settings: windowed + resizable:false becomes WindowedFixed")
{
    auto parsed = Settings::Deserialize(R"({"version":1,"window":{"mode":"windowed","resizable":false}})");
    CHECK(parsed && parsed->Window.Mode == WindowMode::WindowedFixed);
    CHECK(parsed && !parsed->Window.Resizable);
    parsed = Settings::Deserialize(R"({"version":1,"window":{"mode":"windowed","resizable":true}})");
    CHECK(parsed && parsed->Window.Mode == WindowMode::Windowed);
    CHECK(parsed && parsed->Window.Resizable);
    parsed = Settings::Deserialize(R"({"version":1,"window":{"mode":"windowed_fixed"}})");
    CHECK(parsed && parsed->Window.Mode == WindowMode::WindowedFixed && !parsed->Window.Resizable);
}

TEST_CASE("Settings: far <= near is corrected")
{
    std::vector<std::string> warnings;
    auto parsed = Settings::Deserialize(R"({"version":1,"camera":{"nearPlane":10.0,"farPlane":5.0}})", &warnings);
    CHECK(parsed.has_value());
    CHECK(parsed && parsed->Camera.FarPlane > parsed->Camera.NearPlane);
    CHECK(parsed && parsed->Camera.NearPlane == 10.0f);
    CHECK(!warnings.empty());

    warnings.clear();
    parsed = Settings::Deserialize(R"({"version":1,"camera":{"nearPlane":1.0,"farPlane":1.0}})", &warnings);
    CHECK(parsed && parsed->Camera.FarPlane > parsed->Camera.NearPlane);
    CHECK(!warnings.empty());
}

TEST_CASE("Settings: newer version warns, invalid JSON returns nullopt")
{
    std::vector<std::string> warnings;
    auto parsed = Settings::Deserialize(R"({"version":99,"rendering":{"vsync":true}})", &warnings);
    CHECK(parsed.has_value());
    CHECK(parsed && parsed->Rendering.VSync);
    CHECK(parsed && parsed->Version == AppSettings::kCurrentVersion);
    CHECK(AnyWarningContains(warnings, "99"));

    warnings.clear();
    parsed = Settings::Deserialize(R"({"version":1,"rendering":{"vsync":true,}})", &warnings);
    CHECK(!parsed.has_value());
    CHECK(warnings.size() == 1);

    warnings.clear();
    CHECK(!Settings::Deserialize("[1,2,3]", &warnings).has_value()); // root must be an object
    CHECK(!warnings.empty());
    CHECK(!Settings::Deserialize("").has_value());
}

TEST_CASE("Settings: Diff produces exactly the expected bits")
{
    const AppSettings base;
    auto diff = [&](auto mutate) {
        AppSettings s = base;
        mutate(s);
        return Settings::Diff(base, s);
    };
    CHECK(Settings::Diff(base, base) == SettingsChange::None);
    CHECK(diff([](AppSettings& s) { s.Rendering.VSync = true; }) == SettingsChange::Presentation);
    CHECK(diff([](AppSettings& s) { s.Rendering.TargetFPS = 60; }) == SettingsChange::Presentation);
    CHECK(diff([](AppSettings& s) { s.Rendering.BufferCount = 3; }) == SettingsChange::SwapChain);
    CHECK(diff([](AppSettings& s) { s.Rendering.AllowTearing = false; }) == SettingsChange::SwapChain);
    CHECK(diff([](AppSettings& s) { s.Rendering.MsaaSamples = 8; }) == SettingsChange::AntiAliasing);
    CHECK(diff([](AppSettings& s) { s.Rendering.AntiAliasing = false; }) == SettingsChange::AntiAliasing);
    CHECK(diff([](AppSettings& s) { s.Window.Title = "x"; }) == SettingsChange::WindowTitle);
    CHECK(diff([](AppSettings& s) { s.Window.MonitorId = "id"; }) == SettingsChange::WindowLayout);
    CHECK(diff([](AppSettings& s) { s.Window.MonitorIndex = 1; }) == SettingsChange::WindowLayout);
    CHECK(diff([](AppSettings& s) { s.Window.Mode = WindowMode::Windowed; }) == SettingsChange::WindowLayout);
    CHECK(diff([](AppSettings& s) { s.Window.Width = 800; }) == SettingsChange::WindowLayout);
    CHECK(diff([](AppSettings& s) { s.Window.PositionY = 10; }) == SettingsChange::WindowLayout);
    CHECK(diff([](AppSettings& s) { s.Window.UseNativeResolution = false; }) == SettingsChange::WindowLayout);
    CHECK(diff([](AppSettings& s) { s.Window.Resizable = false; }) == SettingsChange::WindowLayout);
    CHECK(diff([](AppSettings& s) { s.Window.BackgroundColor = Colors::Red; }) == SettingsChange::BackgroundColor);
    CHECK(diff([](AppSettings& s) { s.Font.Size = 20.0f; }) == SettingsChange::Font);
    CHECK(diff([](AppSettings& s) { s.Font.Family = "Arial"; }) == SettingsChange::Font);
    CHECK(diff([](AppSettings& s) { s.Font.Italic = true; }) == SettingsChange::Font);
    CHECK(diff([](AppSettings& s) { s.Camera.FieldOfView = 60.0f; }) == SettingsChange::Camera);
    CHECK(diff([](AppSettings& s) { s.Camera.Projection = ProjectionType::Orthographic; }) == SettingsChange::Camera);
    CHECK(diff([](AppSettings& s) { s.Performance.ShowFPS = true; }) == SettingsChange::Performance);
    CHECK(diff([](AppSettings& s) { s.Performance.HistorySize = 100; }) == SettingsChange::Performance);
    CHECK(diff([](AppSettings& s) { s.Logging.Level = LogLevel::Error; }) == SettingsChange::Logging);
    CHECK(diff([](AppSettings& s) { s.Logging.WriteToFile = true; }) == SettingsChange::Logging);

    CHECK(diff([](AppSettings& s) { s.Rendering.VSync = true; s.Font.Weight = 700; }) ==
          (SettingsChange::Presentation | SettingsChange::Font));
    CHECK(Settings::Diff(base, NonDefaultSettings()) == SettingsChange::All);
}

TEST_CASE("Settings: ApplySettings notifies matching subscribers only")
{
    Settings settings;
    int presentationCalls = 0, fontCalls = 0, allCalls = 0;
    SettingsChange lastPresentationMask = SettingsChange::None;
    const auto pid = settings.Subscribe(SettingsChange::Presentation, [&](const AppSettings& s, SettingsChange c) {
        ++presentationCalls;
        lastPresentationMask = c;
        CHECK(s.Rendering.VSync == settings.GetSettings().Rendering.VSync); // new values already stored
    });
    settings.Subscribe(SettingsChange::Font, [&](const AppSettings&, SettingsChange) { ++fontCalls; });
    settings.Subscribe(SettingsChange::All, [&](const AppSettings&, SettingsChange) { ++allCalls; });

    CHECK(settings.SetVSync(true) == SettingsChange::Presentation);
    CHECK(settings.GetSettings().Rendering.VSync);
    CHECK(presentationCalls == 1);
    CHECK(lastPresentationMask == SettingsChange::Presentation);
    CHECK(fontCalls == 0);
    CHECK(allCalls == 1);

    // No change -> no notification.
    CHECK(settings.SetVSync(true) == SettingsChange::None);
    CHECK(settings.ApplySettings(settings.GetSettings()) == SettingsChange::None);
    CHECK(presentationCalls == 1);
    CHECK(allCalls == 1);

    FontSettings font;
    font.Size = 22.0f;
    CHECK(settings.SetFont(font) == SettingsChange::Font);
    CHECK(fontCalls == 1);
    CHECK(presentationCalls == 1);
    CHECK(allCalls == 2);

    // ApplySettings validates before storing.
    AppSettings bad = settings.GetSettings();
    bad.Window.Width = 1;
    CHECK(settings.ApplySettings(bad) == SettingsChange::WindowLayout);
    CHECK(settings.GetSettings().Window.Width == 320);

    // Unsubscribe.
    settings.Unsubscribe(pid);
    CHECK(settings.SetVSync(false) == SettingsChange::Presentation);
    CHECK(presentationCalls == 1);
    CHECK(allCalls == 4);
    settings.Unsubscribe(12345); // unknown id is harmless

    // Convenience mutators.
    CHECK(settings.SetResolution(1024, 768) == SettingsChange::WindowLayout);
    CHECK(settings.GetSettings().Window.Width == 1024 && !settings.GetSettings().Window.UseNativeResolution);
    CHECK(settings.SetBackgroundColor(Colors::Blue) == SettingsChange::BackgroundColor);
    CHECK(settings.SetMonitor(1, "abc") == SettingsChange::WindowLayout);
    CHECK(settings.SetTargetFPS(60) == SettingsChange::Presentation);
    CHECK(settings.SetAntiAliasing(false) == SettingsChange::AntiAliasing);
    CHECK(settings.SetWindowMode(WindowMode::Windowed) == SettingsChange::WindowLayout);

    // Reset keeps the monitor.
    settings.ResetSettings();
    CHECK(settings.GetSettings().Window.MonitorIndex == 1);
    CHECK(settings.GetSettings().Window.MonitorId == "abc");
    CHECK(settings.GetSettings().Rendering.TargetFPS == 240);
}

TEST_CASE("Settings: re-entrant ApplySettings from a listener")
{
    Settings settings;
    int fontCalls = 0, presentationCalls = 0;
    settings.Subscribe(SettingsChange::Presentation, [&](const AppSettings& s, SettingsChange) {
        ++presentationCalls;
        if (s.Rendering.VSync && s.Font.Size != 30.0f)
        {
            FontSettings f = s.Font;
            f.Size = 30.0f;
            settings.SetFont(f); // nested change
        }
    });
    settings.Subscribe(SettingsChange::Font, [&](const AppSettings& s, SettingsChange c) {
        ++fontCalls;
        CHECK(c == SettingsChange::Font);
        CHECK(s.Font.Size == 30.0f);
    });
    // A listener subscribing during notification must not break iteration.
    settings.Subscribe(SettingsChange::Presentation, [&](const AppSettings&, SettingsChange) {
        settings.Subscribe(SettingsChange::Camera, [](const AppSettings&, SettingsChange) {});
    });

    settings.SetVSync(true);
    CHECK(presentationCalls == 1);
    CHECK(fontCalls == 1);
    CHECK(settings.GetSettings().Rendering.VSync);
    CHECK(settings.GetSettings().Font.Size == 30.0f);
}

TEST_CASE("Settings: Save/Load round trip via a temp file (atomic write)")
{
    const std::filesystem::path dir = MakeTempDir("gfx_settings_test");
    const std::filesystem::path file = dir / "settings.json";
    std::filesystem::path tmp = file;
    tmp += ".tmp";

    {
        Settings settings(file);
        CHECK(settings.GetFilePath() == file);
        // Missing file: returns false, keeps values, writes defaults.
        CHECK(!settings.LoadSettings());
        CHECK(settings.GetSettings() == AppSettings{});
        CHECK(std::filesystem::exists(file));
        CHECK(!std::filesystem::exists(tmp));
        const auto written = Settings::Deserialize(ReadFile(file));
        CHECK(written && *written == AppSettings{});

        settings.ApplySettings(NonDefaultSettings());
        CHECK(settings.SaveSettings());
        CHECK(!std::filesystem::exists(tmp));
        // Overwriting an existing file also works.
        CHECK(settings.SaveSettings());
        CHECK(!std::filesystem::exists(tmp));
    }
    {
        Settings loaded(file);
        int calls = 0;
        loaded.Subscribe(SettingsChange::All, [&](const AppSettings&, SettingsChange) { ++calls; });
        CHECK(loaded.LoadSettings());
        CHECK(loaded.GetSettings() == NonDefaultSettings());
        CHECK(calls == 1);
    }
    {
        // Malformed file: false, current values kept, file not overwritten.
        const std::string garbage = "{ \"version\": 1, \"window\": { ";
        WriteFile(file, garbage);
        Settings settings(file);
        settings.SetVSync(true);
        const AppSettings before = settings.GetSettings();
        CHECK(!settings.LoadSettings());
        CHECK(settings.GetSettings() == before);
        CHECK(ReadFile(file) == garbage);
    }
    {
        // Nested directory gets created; empty path fails.
        Settings nested(dir / "a" / "b" / "settings.json");
        CHECK(nested.SaveSettings());
        CHECK(std::filesystem::exists(dir / "a" / "b" / "settings.json"));
        Settings none;
        CHECK(!none.SaveSettings());
    }

    std::error_code ec;
    std::filesystem::remove_all(dir, ec);
    CHECK(!std::filesystem::exists(dir));
}

// ============================================================================
// Logger
// ============================================================================

TEST_CASE("Logger: ParseLevel / LevelName")
{
    CHECK(Logger::ParseLevel("trace") == LogLevel::Trace);
    CHECK(Logger::ParseLevel("DEBUG") == LogLevel::Debug);
    CHECK(Logger::ParseLevel("Info") == LogLevel::Info);
    CHECK(Logger::ParseLevel("warning") == LogLevel::Warning);
    CHECK(Logger::ParseLevel("WARN") == LogLevel::Warning);
    CHECK(Logger::ParseLevel("error") == LogLevel::Error);
    CHECK(Logger::ParseLevel("Critical") == LogLevel::Critical);
    CHECK(Logger::ParseLevel("crit") == LogLevel::Critical);
    CHECK(Logger::ParseLevel("off") == LogLevel::Off);
    CHECK(Logger::ParseLevel("none") == LogLevel::Off);
    CHECK(!Logger::ParseLevel("").has_value());
    CHECK(!Logger::ParseLevel("verbose").has_value());
    CHECK(!Logger::ParseLevel("info ").has_value());
    CHECK(!Logger::ParseLevel("inf").has_value());
    CHECK(!Logger::ParseLevel("infox").has_value());

    for (LogLevel l : { LogLevel::Trace, LogLevel::Debug, LogLevel::Info, LogLevel::Warning, LogLevel::Error,
                        LogLevel::Critical, LogLevel::Off })
    {
        CHECK(!Logger::LevelName(l).empty());
        CHECK(Logger::ParseLevel(Logger::LevelName(l)) == l);
    }
}

TEST_CASE("Logger: IsEnabled respects level and Enabled=false")
{
    LoggerConfig cfg;
    cfg.Level = LogLevel::Warning;
    cfg.DebugOutput = false;
    cfg.StdErrOutput = false;
    Logger::Configure(cfg);
    CHECK(!Logger::IsEnabled(LogLevel::Debug));
    CHECK(!Logger::IsEnabled(LogLevel::Info));
    CHECK(Logger::IsEnabled(LogLevel::Warning));
    CHECK(Logger::IsEnabled(LogLevel::Critical));
    CHECK(!Logger::IsEnabled(LogLevel::Off));
    CHECK(Logger::GetConfig().Level == LogLevel::Warning);

    cfg.Level = LogLevel::Trace;
    Logger::Configure(cfg);
    CHECK(Logger::IsEnabled(LogLevel::Trace));
    CHECK(!Logger::IsEnabled(LogLevel::Off));

    cfg.Enabled = false;
    Logger::Configure(cfg);
    CHECK(!Logger::IsEnabled(LogLevel::Critical));
    CHECK(!Logger::IsEnabled(LogLevel::Error));

    cfg.Enabled = true;
    cfg.Level = LogLevel::Off;
    Logger::Configure(cfg);
    CHECK(!Logger::IsEnabled(LogLevel::Critical));

    RestoreTestLogger();
}

TEST_CASE("Logger: sink receives formatted lines")
{
    std::vector<std::pair<LogLevel, std::string>> lines;
    LoggerConfig cfg;
    cfg.Level = LogLevel::Info;
    cfg.DebugOutput = false;
    cfg.StdErrOutput = false;
    Logger::Configure(cfg);
    Logger::SetSink([&](LogLevel level, std::string_view line) { lines.emplace_back(level, std::string(line)); });

    LOG_INFO("hello {} {}", 42, "world");
    LOG_DEBUG("filtered {}", 1);
    LOG_ERROR("bad thing");
    CHECK(lines.size() == 2);
    if (lines.size() == 2)
    {
        CHECK(lines[0].first == LogLevel::Info);
        CHECK(Contains(lines[0].second, "hello 42 world"));
        CHECK(Contains(lines[0].second, Logger::LevelName(LogLevel::Info)));
        CHECK(Contains(lines[0].second, "CoreTests.cpp"));
        CHECK(!Contains(lines[0].second, "Tests/CoreTests.cpp")); // file name only, not the path
        CHECK(lines[1].first == LogLevel::Error);
        CHECK(Contains(lines[1].second, Logger::LevelName(LogLevel::Error)));
        CHECK(Contains(lines[1].second, "bad thing"));
    }

    // GFX_FAILED logs at Error with the HRESULT text.
    lines.clear();
    const long deviceRemoved = static_cast<long>(static_cast<std::int32_t>(0x887A0005u));
    CHECK(GFX_FAILED(deviceRemoved, "Present"));
    CHECK(!GFX_FAILED(0, "Nothing"));
    CHECK(lines.size() == 1);
    if (!lines.empty())
    {
        CHECK(lines[0].first == LogLevel::Error);
        CHECK(Contains(lines[0].second, "Present"));
        CHECK(Contains(lines[0].second, "DXGI_ERROR_DEVICE_REMOVED"));
    }

    // Disabled logger: nothing reaches the sink.
    lines.clear();
    cfg.Enabled = false;
    Logger::Configure(cfg);
    LOG_CRITICAL("should not appear");
    Logger::Write(LogLevel::Critical, "direct");
    CHECK(lines.empty());

    RestoreTestLogger();
}

TEST_CASE("Logger: HResultToString and CheckFailed")
{
    const long deviceRemoved = static_cast<long>(static_cast<std::int32_t>(0x887A0005u));
    const std::string s = HResultToString(deviceRemoved);
    CHECK(Contains(s, "0x887A0005"));
    CHECK(Contains(s, "DXGI_ERROR_DEVICE_REMOVED"));
    const std::string unknown = HResultToString(static_cast<long>(static_cast<std::int32_t>(0x80001234u)));
    CHECK(Contains(unknown, "0x80001234"));

    // CheckFailed: S_OK / positive success codes are not failures, negative are.
    CHECK(!CheckFailed(0, "ok"));
    CHECK(!CheckFailed(1, "S_FALSE"));
    CHECK(CheckFailed(-1, "neg"));
    CHECK(CheckFailed(deviceRemoved, "removed"));
}

TEST_CASE("Logger: file logging and rotation")
{
    const std::filesystem::path dir = MakeTempDir("gfx_logger_test");
    const std::filesystem::path file = dir / "test.log";

    LoggerConfig cfg;
    cfg.Level = LogLevel::Info;
    cfg.DebugOutput = false;
    cfg.StdErrOutput = false;
    cfg.WriteToFile = true;
    cfg.FilePath = file;
    cfg.MaxFileBytes = 256;
    cfg.MaxRotatedFiles = 2;
    Logger::Configure(cfg);

    for (int i = 0; i < 60; ++i)
        LOG_INFO("rotation test line {:03} with some padding text", i);
    Logger::Flush();

    CHECK(std::filesystem::exists(file));
    CHECK(std::filesystem::exists(dir / "test.1.log"));
    CHECK(std::filesystem::exists(dir / "test.2.log"));
    CHECK(!std::filesystem::exists(dir / "test.3.log")); // MaxRotatedFiles respected
    std::error_code ec;
    CHECK(std::filesystem::file_size(dir / "test.1.log", ec) >= 256);
    // The newest line is in the current (or just-rotated) file; the oldest lines were dropped.
    CHECK(Contains(ReadFile(file) + ReadFile(dir / "test.1.log"), "line 059"));
    CHECK(!Contains(ReadFile(file) + ReadFile(dir / "test.1.log") + ReadFile(dir / "test.2.log"), "line 000"));
    CHECK(!Contains(ReadFile(dir / "test.2.log"), "line 059"));

    // Restore the runner's config (closes the file) and clean up.
    RestoreTestLogger();
    CHECK(!Logger::GetConfig().WriteToFile);
    CHECK(Logger::GetConfig().Level == LogLevel::Warning);
    CHECK(!Logger::IsEnabled(LogLevel::Info));
    std::filesystem::remove_all(dir, ec);
    CHECK(!std::filesystem::exists(dir));
}
