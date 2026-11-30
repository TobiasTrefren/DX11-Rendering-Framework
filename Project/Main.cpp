// Main.cpp: application setup, demo content, input and the render loop.
//
// Demo controls:
//   F11       fullscreen / windowed        M      next monitor
//   V         VSync on/off                 L      logo on/off
//   Space     replay the logo animation    Up/Dn  logo size
//   G         logo glitch on/off           [ ]    glitch size
//   T         logo mouse tilt on/off
//   F         next font family             +/-    font size
//   B         bold on/off                  Esc    quit
// Any .ttf/.otf next to the executable (or in a "Fonts" folder) is loaded and
// added to the font cycle.

#include "Draw.h"
#include "Logo.h"
#include "Objects.h"
#include "Settings.h"
#include "Window.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <filesystem>
#include <string>
#include <vector>
#include <cwctype>

namespace
{
    Settings g_settings;       // edit at runtime, then call ApplySettings()
    Window g_window;
    Draw g_draw;
    Logo g_logo;
    Objects g_objects;

    std::vector<std::wstring> g_fontFamilies = { L"Segoe UI", L"Consolas", L"Georgia", L"Times New Roman" };
    size_t g_fontIndex = 0;
    int g_image = 0;
    ObjectId g_infoText = 0, g_fpsText = 0, g_movingCircle = 0;

    void ApplySettings()
    {
        g_window.Apply(g_settings);
        g_draw.SetDefaultFont(g_settings.fontFamily, g_settings.fontSize, g_settings.fontWeight);
    }

    // Loads custom fonts shipped next to the executable (optional).
    void LoadCustomFonts()
    {
        wchar_t exe[MAX_PATH] = {};
        GetModuleFileNameW(nullptr, exe, MAX_PATH);
        const std::filesystem::path dir = std::filesystem::path(exe).parent_path();
        std::error_code ec;
        for (const std::filesystem::path& folder : { dir, dir / L"Fonts" })
            for (const auto& entry : std::filesystem::directory_iterator(folder, ec))
            {
                std::wstring ext = entry.path().extension().wstring();
                for (wchar_t& c : ext) c = static_cast<wchar_t>(towlower(c));
                if ((ext == L".ttf" || ext == L".otf") && g_draw.LoadFont(entry.path().wstring()))
                    g_fontFamilies.push_back(entry.path().stem().wstring()); // usually the family name
            }
    }

    // A small generated image (hue gradient with a soft alpha edge).
    int CreateDemoImage()
    {
        constexpr UINT size = 64;
        std::vector<std::uint32_t> pixels(size * size);
        for (UINT y = 0; y < size; ++y)
            for (UINT x = 0; x < size; ++x)
            {
                const float u = static_cast<float>(x) / size, v = static_cast<float>(y) / size;
                const float dx = u - 0.5f, dy = v - 0.5f;
                const float alpha = std::clamp(1.0f - std::sqrt(dx * dx + dy * dy) * 2.0f, 0.0f, 1.0f);
                const auto r = static_cast<std::uint32_t>(255 * u), g = static_cast<std::uint32_t>(180 * v), b = 255u;
                pixels[y * size + x] = (static_cast<std::uint32_t>(alpha * 255) << 24) | (r << 16) | (g << 8) | b;
            }
        return g_draw.CreateImage(pixels.data(), size, size);
    }

    // (Re)creates the demo objects for the current window size.
    void BuildDemo()
    {
        g_objects.Clear();
        const float m = 24.0f;
        const float bottom = g_draw.Height() - 120.0f;
        auto add = [](Object o) { return g_objects.Add(o); };

        add({ .type = ObjectType::Text, .x = m, .y = m, .color = Color::Hex(0xFFFFFF), .text = L"Simple DirectX 11 renderer",
              .fontSize = 28.0f, .fontWeight = 700 });
        g_infoText = add({ .type = ObjectType::Text, .x = m, .y = m + 40, .color = Color::Hex(0x8A93A6) });
        g_fpsText = add({ .type = ObjectType::Text, .x = g_draw.Width() - m, .y = m, .color = Color::Hex(0x8A93A6),
                          .text = L"" });

        // A row of basic shapes along the bottom.
        float x = m;
        add({ .type = ObjectType::Line, .x = x, .y = bottom + 80, .x2 = x + 70, .y2 = bottom, .thickness = 3, .color = Color::Hex(0xFFFFFF) });
        x += 100;
        add({ .type = ObjectType::Rect, .x = x, .y = bottom, .width = 80, .height = 80, .thickness = 2, .color = Color::Hex(0x4FA3FF) });
        x += 110;
        add({ .type = ObjectType::FilledRect, .x = x, .y = bottom, .width = 80, .height = 80, .color = Color::Hex(0x4FA3FF, 0.6f) });
        x += 110;
        add({ .type = ObjectType::RoundedRect, .x = x, .y = bottom, .width = 80, .height = 80, .radius = 16, .thickness = 2, .color = Color::Hex(0xFF72B6) });
        x += 110;
        add({ .type = ObjectType::FilledRoundedRect, .x = x, .y = bottom, .width = 80, .height = 80, .radius = 16, .color = Color::Hex(0xFF72B6, 0.75f) });
        x += 110;
        add({ .type = ObjectType::Circle, .x = x + 40, .y = bottom + 40, .radius = 40, .thickness = 2, .color = Color::Hex(0xFFD43B) });
        x += 110;
        add({ .type = ObjectType::FilledCircle, .x = x + 40, .y = bottom + 40, .radius = 40, .color = Color::Hex(0xFFD43B, 0.7f) });
        x += 110;
        add({ .type = ObjectType::Triangle, .x = x + 40, .y = bottom, .x2 = x + 80, .y2 = bottom + 80, .x3 = x, .y3 = bottom + 80,
              .thickness = 2, .color = Color::Hex(0x8C5CFF) });
        x += 110;
        add({ .type = ObjectType::FilledTriangle, .x = x + 40, .y = bottom, .x2 = x + 80, .y2 = bottom + 80, .x3 = x, .y3 = bottom + 80,
              .color = Color::Hex(0x8C5CFF, 0.8f) });
        x += 110;
        add({ .type = ObjectType::Image, .x = x, .y = bottom, .width = 80, .height = 80, .color = Color::Hex(0xFFFFFF), .image = g_image });

        // An animated object, updated every frame through its id.
        g_movingCircle = add({ .type = ObjectType::FilledCircle, .y = bottom - 40, .radius = 8, .color = Color::Hex(0x00B4FF) });

        // Text samples in the default (configurable) font.
        add({ .type = ObjectType::Text, .x = m, .y = m + 80, .color = Color::Hex(0xFFFFFF),
              .text = L"Default font: change with F (family), +/- (size), B (bold)" });
        add({ .type = ObjectType::Text, .x = m, .y = m + 110, .color = Color::Hex(0xFFFFFF, 0.5f),
              .text = L"50% opacity text · Unicode: Ελληνικά · 日本語 ★" });
        add({ .type = ObjectType::Text, .x = m, .y = m + 140, .color = Color::Hex(0x3CCBFF), .text = L"Consolas 16 monospace",
              .fontFamily = L"Consolas", .fontSize = 16 });
    }

    std::wstring InfoLine()
    {
        const auto& monitors = g_window.GetMonitors();
        const int index = g_window.GetMonitorIndex();
        std::wstring s = L"Monitor " + std::to_wstring(index + 1) + L"/" + std::to_wstring(monitors.size());
        if (index < static_cast<int>(monitors.size()))
            s += L" (" + monitors[static_cast<size_t>(index)].name + L")";
        s += L"  |  " + std::to_wstring(g_window.GetWidth()) + L"x" + std::to_wstring(g_window.GetHeight()) + L" px";
        s += L"  |  DPI " + std::to_wstring(g_window.GetDpi());
        s += g_settings.fullscreen ? L"  |  borderless fullscreen" : L"  |  windowed";
        s += g_settings.vsync ? L"  |  VSync on" : L"  |  VSync off";
        s += L"  |  font " + g_settings.fontFamily + L" " + std::to_wstring(static_cast<int>(g_settings.fontSize));
        return s;
    }

    void OnKey(UINT key)
    {
        Settings& s = g_settings;
        switch (key)
        {
        case VK_ESCAPE: PostMessageW(g_window.GetHandle(), WM_CLOSE, 0, 0); return;
        case VK_F11: s.fullscreen = !s.fullscreen; break;
        case 'M':
            g_window.RefreshMonitors();
            s.monitorIndex = (g_window.GetMonitorIndex() + 1) % std::max<int>(1, static_cast<int>(g_window.GetMonitors().size()));
            break;
        case 'V': s.vsync = !s.vsync; return;
        case 'L': s.logoEnabled = !s.logoEnabled; g_logo.Restart(); return;
        case VK_SPACE: g_logo.Restart(); return;
        case VK_UP: s.logoWidth = s.logoHeight = std::min(s.logoWidth + 20.0f, 600.0f); return;
        case VK_DOWN: s.logoWidth = s.logoHeight = std::max(s.logoWidth - 20.0f, 40.0f); return;
        case 'G': s.logoGlitch = !s.logoGlitch; return;
        case VK_OEM_4: s.logoGlitchSize = std::max(s.logoGlitchSize - 1.0f, 0.0f); return;  // [
        case VK_OEM_6: s.logoGlitchSize = std::min(s.logoGlitchSize + 1.0f, 40.0f); return; // ]
        case 'T': s.logoTilt = !s.logoTilt; return;
        case 'F': g_fontIndex = (g_fontIndex + 1) % g_fontFamilies.size(); s.fontFamily = g_fontFamilies[g_fontIndex]; break;
        case VK_OEM_PLUS: case VK_ADD: s.fontSize = std::min(s.fontSize + 2.0f, 72.0f); break;
        case VK_OEM_MINUS: case VK_SUBTRACT: s.fontSize = std::max(s.fontSize - 2.0f, 8.0f); break;
        case 'B': s.fontWeight = s.fontWeight >= 700 ? 400 : 700; break;
        default: return;
        }
        ApplySettings();
    }
}

int WINAPI wWinMain(HINSTANCE, HINSTANCE, PWSTR, int)
{
    if (!g_window.Create(g_settings))
        return 1;
    if (!g_draw.Init(g_window.GetHandle(), g_window.GetWidth(), g_window.GetHeight(), g_window.GetDpi()))
    {
        MessageBoxW(g_window.GetHandle(), L"Direct3D 11 / Direct2D initialization failed.", L"NULLFACE", MB_ICONERROR);
        return 1;
    }
    g_logo.Init(g_draw);
    LoadCustomFonts();
    g_image = CreateDemoImage();
    g_window.onKey = OnKey;
    ApplySettings();
    BuildDemo();

    using Clock = std::chrono::steady_clock;
    auto last = Clock::now();
    float elapsed = 0.0f, fpsTimer = 0.0f;
    int frames = 0;

    while (g_window.ProcessMessages())
    {
        if (g_window.ConsumeResize())
        {
            g_draw.Resize(g_window.GetWidth(), g_window.GetHeight(), g_window.GetDpi());
            BuildDemo();
        }

        const auto now = Clock::now();
        const float dt = std::min(std::chrono::duration<float>(now - last).count(), 0.1f);
        last = now;
        elapsed += dt;

        // ---- Update ----
        g_logo.Update(dt, g_settings);
        if (Object* circle = g_objects.Find(g_movingCircle))
            circle->x = 40.0f + (g_draw.Width() - 80.0f) * (0.5f + 0.5f * std::sin(elapsed * 0.8f));
        ++frames;
        fpsTimer += dt;
        if (fpsTimer >= 0.5f)
        {
            if (Object* fps = g_objects.Find(g_fpsText))
            {
                fps->text = std::to_wstring(static_cast<int>(std::lround(frames / fpsTimer))) + L" FPS";
                fps->x = g_draw.Width() - 24.0f - g_draw.MeasureText(fps->text).width;
            }
            if (Object* info = g_objects.Find(g_infoText))
                info->text = InfoLine();
            frames = 0;
            fpsTimer = 0.0f;
        }

        // ---- Render ----
        if (g_window.IsMinimized())
            continue;
        if (g_draw.BeginFrame(g_settings.background))
        {
            DrawObjects(g_draw, g_objects);
            g_logo.Render(g_draw, g_settings);
            g_draw.EndFrame(g_settings.vsync, g_settings.fpsLimit);
        }
    }

    // Cleanup in reverse order of creation (the GPU resources go before the window).
    g_objects.Clear();
    g_draw.Shutdown();
    g_window.Destroy();
    return 0;
}
