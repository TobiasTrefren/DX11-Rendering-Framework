#include "DemoScene.h"

#include "../Core/Logger.h"
#include "../Core/Win32.h"
#include "../Math/WorldToScreen.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <format>
#include <fstream>

namespace Gfx
{
namespace
{
    constexpr Color kPanelFill   = Color::FromHexValue(0x12151CFF);
    constexpr Color kPanelBorder = Color::FromHexValue(0x2A3140FF);
    constexpr Color kAccent      = Color::FromHexValue(0x4FA3FFFF);
    constexpr Color kMuted       = Color::FromHexValue(0x8A93A6FF);

    constexpr std::array<Color, 3> kBackgrounds = { Colors::Black, Color::FromHexValue(0x0B1020FF), Color::FromHexValue(0x1A1A1AFF) };
    constexpr std::array<std::array<int, 2>, 4> kResolutions = { { { 1280, 720 }, { 1600, 900 }, { 1920, 1080 }, { 2560, 1440 } } };
    constexpr std::array<int, 5> kFpsTargets = { 60, 120, 144, 240, 0 };
    constexpr std::array<WindowMode, 4> kModes = { WindowMode::BorderlessFullscreen, WindowMode::ExclusiveFullscreen,
                                                   WindowMode::Windowed, WindowMode::WindowedFixed };

    [[nodiscard]] std::uint32_t NextRandom(std::uint32_t& state) noexcept
    {
        state = state * 1664525u + 1013904223u; // LCG: deterministic, local
        return state;
    }
    [[nodiscard]] float RandomUnit(std::uint32_t& state) noexcept
    {
        return static_cast<float>(NextRandom(state) >> 8) / static_cast<float>(1u << 24);
    }

    [[nodiscard]] bool KeyHeld(int vk) noexcept { return (GetKeyState(vk) & 0x8000) != 0; }

    // Uncompressed 24-bit bottom-up BMP encoder (used to generate a file and a memory image).
    std::vector<std::byte> EncodeBmp(const std::vector<std::uint8_t>& rgba, std::uint32_t w, std::uint32_t h)
    {
        const std::uint32_t rowSize = (w * 3 + 3) & ~3u;
        const std::uint32_t dataSize = rowSize * h;
        std::vector<std::byte> out(54 + dataSize, std::byte{ 0 });
        auto put16 = [&](std::size_t at, std::uint32_t v) { out[at] = std::byte(v & 0xFF); out[at + 1] = std::byte((v >> 8) & 0xFF); };
        auto put32 = [&](std::size_t at, std::uint32_t v) { put16(at, v & 0xFFFF); put16(at + 2, v >> 16); };
        out[0] = std::byte{ 'B' };
        out[1] = std::byte{ 'M' };
        put32(2, 54 + dataSize);
        put32(10, 54);
        put32(14, 40);
        put32(18, w);
        put32(22, h);
        put16(26, 1);
        put16(28, 24);
        put32(34, dataSize);
        for (std::uint32_t y = 0; y < h; ++y)
        {
            const std::size_t row = 54 + static_cast<std::size_t>(h - 1 - y) * rowSize;
            for (std::uint32_t x = 0; x < w; ++x)
            {
                const std::size_t src = (static_cast<std::size_t>(y) * w + x) * 4;
                out[row + x * 3 + 0] = std::byte{ rgba[src + 2] };
                out[row + x * 3 + 1] = std::byte{ rgba[src + 1] };
                out[row + x * 3 + 2] = std::byte{ rgba[src + 0] };
            }
        }
        return out;
    }

    void PutPixel(std::vector<std::uint8_t>& px, std::uint32_t w, std::uint32_t x, std::uint32_t y, const Color& c)
    {
        const std::size_t i = (static_cast<std::size_t>(y) * w + x) * 4;
        const std::uint32_t packed = c.Clamped().ToRGBA8Packed();
        px[i + 0] = static_cast<std::uint8_t>(packed & 0xFF);
        px[i + 1] = static_cast<std::uint8_t>((packed >> 8) & 0xFF);
        px[i + 2] = static_cast<std::uint8_t>((packed >> 16) & 0xFF);
        px[i + 3] = static_cast<std::uint8_t>(packed >> 24);
    }

    [[nodiscard]] std::uint32_t Pack(const Color& c) noexcept { return c.ToRGBA8Packed(); }
}

DemoScene::~DemoScene()
{
    if (m_renderer)
        m_renderer->RemoveDeviceListener(this);
}

// ---- Initialization -------------------------------------------------------------

bool DemoScene::OnInitialize(AppContext& ctx)
{
    m_renderer = &ctx.Renderer;

    m_titleFont  = ctx.Fonts.GetFont({ "Segoe UI", 26.0f, 700 });
    m_headerFont = ctx.Fonts.GetFont({ "Segoe UI", 15.0f, 600 });
    m_bodyFont   = ctx.Fonts.GetFont({ "Segoe UI", 13.0f, 400 });
    m_monoFont   = ctx.Fonts.GetFont({ "Consolas", 12.5f, 400 });
    BuildFontSamples(ctx);
    CreateTextures(ctx);

    ShaderDesc desc;
    desc.Name = "Basic3D";
    desc.File = "Basic3D.hlsl";
    desc.Layout = { { "POSITION", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0 }, { "COLOR", 0, DXGI_FORMAT_R8G8B8A8_UNORM, 12 } };
    m_shader3D = ctx.Shaders.Load(desc);
    if (!m_shader3D || !Create3DResources(ctx.Renderer))
    {
        LOG_ERROR("Demo: 3D resources unavailable");
        return false;
    }
    ctx.Renderer.AddDeviceListener(this);

    // Animations.
    m_easings = { Easing::Type::Linear, Easing::Type::EaseInOut, Easing::Type::EaseInOutCubic,
                  Easing::Type::EaseOutBack, Easing::Type::EaseOutElastic, Easing::Type::EaseOutBounce };
    for (std::size_t i = 0; i < kEasingCount; ++i)
        m_easingTweens[i] = Tween<float>(0.0f, 1.0f, 1.8f, m_easings[i], LoopMode::PingPong);
    m_spring = Spring<Vector2>({ 0.5f, 0.5f }, 1.6f, 0.35f);
    m_colorTween = ColorTransition(Colors::SkyBlue, Colors::Orange, 0.8f, Easing::Type::EaseInOut);
    m_pulse = OpacityTransition(0.15f, 1.0f, 1.2f, Easing::Type::SmoothStep, LoopMode::PingPong);
    m_grow = SizeTransition({ 0.35f, 0.35f }, { 1.0f, 0.7f }, 1.6f, Easing::Type::EaseInOutCubic, LoopMode::PingPong);

    // Probes far outside the scene: they leave the view as the camera orbits,
    // exercising OffScreen / BehindCamera classification.
    m_probes = { Vector3{ 16, 0, 0 }, Vector3{ -16, 0, 0 }, Vector3{ 0, 0, 16 }, Vector3{ 0, 0, -16 }, Vector3{ 0, 9, 0 } };
    return true;
}

bool DemoScene::Create3DResources(Renderer& renderer)
{
    std::vector<SceneVertex> v;
    v.reserve(200);
    const std::uint32_t gridColor = Pack(Color::FromHexValue(0x3A4252FF));
    const std::uint32_t gridMajor = Pack(Color::FromHexValue(0x5A6478FF));
    for (int i = -10; i <= 10; ++i)
    {
        const float f = static_cast<float>(i);
        const std::uint32_t c = (i % 5 == 0) ? gridMajor : gridColor;
        v.push_back({ { f, 0.0f, -10.0f }, c });
        v.push_back({ { f, 0.0f, 10.0f }, c });
        v.push_back({ { -10.0f, 0.0f, f }, c });
        v.push_back({ { 10.0f, 0.0f, f }, c });
    }
    // Axes: X red, Y green, Z blue (drawn slightly above the grid).
    v.push_back({ { 0, 0.01f, 0 }, Pack(Colors::Red) });   v.push_back({ { 5, 0.01f, 0 }, Pack(Colors::Red) });
    v.push_back({ { 0, 0, 0 }, Pack(Colors::Green) });     v.push_back({ { 0, 5, 0 }, Pack(Colors::Green) });
    v.push_back({ { 0, 0.01f, 0 }, Pack(Colors::Blue) });  v.push_back({ { 0, 0.01f, 5 }, Pack(Colors::Blue) });
    m_staticVertexCount = static_cast<std::uint32_t>(v.size());

    // Unit cube edges (local space); the corners double as projection probes.
    for (int i = 0; i < 8; ++i)
        m_cubeCorners[static_cast<std::size_t>(i)] = { (i & 1) ? 1.0f : -1.0f, (i & 2) ? 1.0f : -1.0f, (i & 4) ? 1.0f : -1.0f };
    m_cubeFirst = static_cast<std::uint32_t>(v.size());
    const std::uint32_t cubeColor = Pack(Colors::Cyan);
    for (int i = 0; i < 8; ++i)
        for (int bit = 1; bit <= 4; bit <<= 1)
            if (!(i & bit))
            {
                v.push_back({ m_cubeCorners[static_cast<std::size_t>(i)], cubeColor });
                v.push_back({ m_cubeCorners[static_cast<std::size_t>(i | bit)], cubeColor });
            }
    m_cubeCount = static_cast<std::uint32_t>(v.size()) - m_cubeFirst;

    m_sceneVB = renderer.CreateVertexBuffer(v.data(), sizeof(SceneVertex), static_cast<std::uint32_t>(v.size()), false);
    return m_sceneVB && m_sceneCB.Create(renderer);
}

void DemoScene::OnDeviceLost()
{
    m_sceneVB.Reset();
    m_sceneCB.Release();
}

bool DemoScene::OnDeviceRestored(Renderer& renderer)
{
    return Create3DResources(renderer);
}

void DemoScene::CreateTextures(AppContext& ctx)
{
    // Checkerboard with a radial alpha falloff (shows transparency/premultiplied blending).
    {
        constexpr std::uint32_t n = 128;
        std::vector<std::uint8_t> px(n * n * 4);
        for (std::uint32_t y = 0; y < n; ++y)
            for (std::uint32_t x = 0; x < n; ++x)
            {
                const bool odd = ((x / 16) + (y / 16)) & 1;
                const float dx = (static_cast<float>(x) + 0.5f) / n - 0.5f, dy = (static_cast<float>(y) + 0.5f) / n - 0.5f;
                const float alpha = Saturate(1.0f - std::sqrt(dx * dx + dy * dy) * 2.0f);
                PutPixel(px, n, x, y, (odd ? Colors::White : Colors::SkyBlue).WithAlpha(alpha));
            }
        m_checker = ctx.Textures.CreateFromPixels("demo:checker", px, n, n);
    }
    // Hue/value field.
    {
        constexpr std::uint32_t w = 256, h = 128;
        std::vector<std::uint8_t> px(w * h * 4);
        for (std::uint32_t y = 0; y < h; ++y)
            for (std::uint32_t x = 0; x < w; ++x)
                PutPixel(px, w, x, y, Color::FromHSV(360.0f * static_cast<float>(x) / w, 1.0f, 1.0f - 0.8f * static_cast<float>(y) / h));
        m_hues = ctx.Textures.CreateFromPixels("demo:hues", px, w, h);
    }
    // Plasma.
    {
        constexpr std::uint32_t n = 128;
        std::vector<std::uint8_t> px(n * n * 4);
        for (std::uint32_t y = 0; y < n; ++y)
            for (std::uint32_t x = 0; x < n; ++x)
            {
                const float fx = static_cast<float>(x), fy = static_cast<float>(y);
                const float v = std::sin(fx * 0.09f) + std::sin(fy * 0.11f) + std::sin((fx + fy) * 0.06f) +
                                std::sin(std::sqrt(fx * fx + fy * fy) * 0.12f);
                PutPixel(px, n, x, y, Color::FromHSV(v * 45.0f + 200.0f, 0.75f, 0.95f));
            }
        m_plasma = ctx.Textures.CreateFromPixels("demo:plasma", px, n, n);
    }
    // 8x8 pixel art, point-filtered so it scales up crisply.
    {
        constexpr std::uint32_t n = 8;
        constexpr const char* art[n] = { "..####..", ".#....#.", "#.#..#.#", "#......#", "#.#..#.#", "#..##..#", ".#....#.", "..####.." };
        std::vector<std::uint8_t> px(n * n * 4);
        for (std::uint32_t y = 0; y < n; ++y)
            for (std::uint32_t x = 0; x < n; ++x)
                PutPixel(px, n, x, y, art[y][x] == '#' ? Colors::Yellow : Colors::Transparent);
        m_pixelArt = ctx.Textures.CreateFromPixels("demo:pixelart", px, n, n, TextureFilter::Point);
    }
    // A generated BMP: written to a file (exercises the WIC file path) and
    // decoded from memory (exercises LoadFromMemory).
    {
        constexpr std::uint32_t w = 96, h = 64;
        std::vector<std::uint8_t> px(w * h * 4);
        for (std::uint32_t y = 0; y < h; ++y)
            for (std::uint32_t x = 0; x < w; ++x)
            {
                const bool ring = std::fabs(std::hypot(static_cast<float>(x) - 48.0f, static_cast<float>(y) - 32.0f) - 22.0f) < 3.0f;
                PutPixel(px, w, x, y, ring ? Colors::White : Lerp(Colors::Purple, Colors::Teal, static_cast<float>(x) / w));
            }
        const std::vector<std::byte> bmp = EncodeBmp(px, w, h);
        m_memoryTexture = ctx.Textures.LoadFromMemory("demo:memory-bmp", bmp);

        std::error_code ec;
        const std::filesystem::path file = std::filesystem::temp_directory_path(ec) / "GfxDemo_generated.bmp";
        {
            std::ofstream out(file, std::ios::binary | std::ios::trunc);
            out.write(reinterpret_cast<const char*>(bmp.data()), static_cast<std::streamsize>(bmp.size()));
        }
        m_fileTexture = ctx.Textures.Load(file);
    }
    // Deliberately missing: shows the visible fallback instead of a crash.
    m_missing = ctx.Textures.Load("this_file_does_not_exist.png");
}

void DemoScene::BuildFontSamples(AppContext& ctx)
{
    m_fontSamples.clear();
    auto add = [&](FontDesc d, std::string label) { m_fontSamples.push_back({ ctx.Fonts.GetFont(d), std::move(label) }); };
    add({ "Segoe UI", 12.0f }, "Segoe UI 12");
    add({ "Segoe UI", 18.0f }, "Segoe UI 18");
    add({ "Segoe UI", 18.0f, 700 }, "Segoe UI 18 Bold");
    add({ "Segoe UI", 18.0f, 400, true }, "Segoe UI 18 Italic");
    add({ "Georgia", 17.0f }, "Georgia 17: serif text");
    add({ "Consolas", 15.0f }, "Consolas 15: 0123456789 {}[] => !=");
    add({ "Segoe UI", 15.0f, 400, false, false }, "Segoe UI 15, aliased (no AA)");
    for (const std::string& family : ctx.Fonts.GetCustomFamilies())
        add({ family, 17.0f }, family + " (Assets/Fonts)");

    m_fontFamilies.clear();
    for (const char* f : { "Segoe UI", "Consolas", "Georgia", "Times New Roman", "Arial", "Verdana" })
        if (ctx.Fonts.IsFamilyAvailable(f))
            m_fontFamilies.emplace_back(f);
    for (const std::string& family : ctx.Fonts.GetCustomFamilies())
        m_fontFamilies.push_back(family);
}

// ---- Update ---------------------------------------------------------------------

void DemoScene::OnUpdate(AppContext& ctx, float dt)
{
    m_time += dt;
    for (Tween<float>& t : m_easingTweens)
        t.Update(dt);

    // Spring follower: the target jumps periodically; the spring chases it.
    m_springTimer += dt;
    if (m_springTimer > 1.6f)
    {
        m_springTimer = 0.0f;
        m_spring.SetTarget({ 0.15f + 0.7f * RandomUnit(m_random), 0.15f + 0.7f * RandomUnit(m_random) });
    }
    m_spring.Update(dt);

    static constexpr std::array<Color, 5> palette = { Colors::SkyBlue, Colors::Orange, Colors::Lime, Colors::Pink, Colors::Purple };
    m_colorTimer += dt;
    if (m_colorTween.IsComplete() && m_colorTimer > 1.2f)
    {
        m_colorTimer = 0.0f;
        m_colorIndex = (m_colorIndex + 1) % palette.size();
        m_colorTween.Retarget(palette[m_colorIndex]);
    }
    m_colorTween.Update(dt);
    m_pulse.Update(dt);
    m_grow.Update(dt);
    m_toastOpacity.Update(dt);

    m_orbitAngle += m_orbitSpeed * dt;

    m_infoTimer += dt;
    if (m_infoTimer > 0.5f)
    {
        m_infoTimer = 0.0f;
        RebuildInfoLines(ctx);
    }
}

void DemoScene::RebuildInfoLines(AppContext& ctx)
{
    const AppSettings& s = ctx.Settings.GetSettings();
    const MonitorInfo* current = ctx.Monitors.GetMonitorForWindow(ctx.Window.GetHandle());
    const MonitorInfo& m = current ? *current : ctx.Window.GetMonitor();
    const WindowPosition pos = ctx.Window.GetPosition();

    m_infoLines.clear();
    m_infoLines.push_back(std::format("Monitor     [{}] {}", m.Index, m.Name));
    m_infoLines.push_back(std::format("Display     {}x{} @ {} Hz, DPI {} ({}%)", m.Width, m.Height, m.RefreshRate, m.Dpi,
                                      static_cast<int>(m.DpiScale * 100.0f + 0.5f)));
    m_infoLines.push_back(std::format("Resolution  {}x{} render target", ctx.Renderer.GetWidth(), ctx.Renderer.GetHeight()));
    m_infoLines.push_back(std::format("Window      {}{} at ({}, {})", ToString(s.Window.Mode),
                                      ctx.Renderer.IsExclusiveFullscreen() ? " [exclusive active]" : "", pos.X, pos.Y));
    m_infoLines.push_back(std::format("Rendering   MSAA x{} | VSync {} | Target {} | Tearing {} | {} buffers",
                                      ctx.Renderer.GetMsaaSamples(), s.Rendering.VSync ? "on" : "off",
                                      s.Rendering.TargetFPS ? std::to_string(s.Rendering.TargetFPS) + " FPS" : std::string("unlimited"),
                                      ctx.Renderer.IsTearingSupported() ? (s.Rendering.AllowTearing ? "on" : "off") : "n/a",
                                      s.Rendering.BufferCount));
    m_infoLines.push_back(std::format("Font        {} {} DIP, weight {}{}", s.Font.Family, s.Font.Size, s.Font.Weight,
                                      s.Font.Italic ? ", italic" : ""));
    m_infoLines.push_back(std::format("Camera      {}, FOV {} deg, near {}, far {}", ToString(s.Camera.Projection),
                                      s.Camera.FieldOfView, s.Camera.NearPlane, s.Camera.FarPlane));
    m_infoLines.push_back(std::format("Monitors ({})", ctx.Monitors.GetCount()));
    for (const MonitorInfo& mon : ctx.Monitors.GetMonitors())
        m_infoLines.push_back(std::format("{} [{}] {}  {}x{}@{}  at ({}, {}){}", mon.Id == m.Id ? '>' : ' ', mon.Index, mon.Name,
                                          mon.Width, mon.Height, mon.RefreshRate, mon.Bounds.Left, mon.Bounds.Top,
                                          mon.IsPrimary ? "  primary" : ""));
}

// ---- Render -----------------------------------------------------------------------

DemoScene::Layout DemoScene::ComputeLayout(const Draw& draw) const
{
    const Vector2 screen = draw.GetScreenSize();
    const float m = draw.Dip(12.0f);
    const float headerH = draw.Dip(64.0f);
    Layout l;
    l.Header = { m, m, screen.x - 2 * m, headerH };
    const float top = l.Header.Bottom() + m;
    const float colW = (screen.x - 4 * m) / 3.0f;
    const float rowH = (screen.y - top - 2 * m) / 2.0f;
    for (int i = 0; i < 6; ++i)
    {
        const int col = i % 3, row = i / 3;
        l.Panels[static_cast<std::size_t>(i)] = { std::floor(m + static_cast<float>(col) * (colW + m)),
                                                  std::floor(top + static_cast<float>(row) * (rowH + m)),
                                                  std::floor(colW), std::floor(rowH) };
    }
    return l;
}

Rect DemoScene::DrawPanel(Draw& draw, const Rect& r, std::string_view title) const
{
    const float radius = draw.Dip(8.0f);
    draw.DrawFilledRoundedRect(r, radius, kPanelFill.WithAlpha(0.92f));
    draw.DrawRoundedRect(r.Inflated(-0.5f, -0.5f), radius, kPanelBorder, 1.0f);
    const float pad = draw.Dip(12.0f);
    draw.DrawText(title, { r.X + pad, r.Y + draw.Dip(8.0f) }, { m_headerFont, kAccent });
    const float titleH = m_headerFont ? m_headerFont->GetLineHeight() : draw.Dip(20.0f);
    return Rect::FromEdges(r.Left() + pad, r.Top() + draw.Dip(8.0f) + titleH + draw.Dip(6.0f), r.Right() - pad, r.Bottom() - pad);
}

void DemoScene::OnRender(AppContext& ctx)
{
    Draw& draw = ctx.Draw;
    const Layout layout = ComputeLayout(draw);

    DrawHeader(ctx, layout.Header);

    static constexpr std::array<std::string_view, 6> titles = { "Display & Settings", "Shapes", "Text",
                                                                "Animation", "Images & Textures", "3D Scene & WorldToScreen" };
    using PanelFn = void (DemoScene::*)(AppContext&, const Rect&);
    static constexpr std::array<PanelFn, 6> panels = { &DemoScene::DrawInfoPanel, &DemoScene::DrawShapesPanel,
                                                       &DemoScene::DrawTextPanel, &DemoScene::DrawAnimationPanel,
                                                       &DemoScene::DrawImagesPanel, &DemoScene::Draw3DPanel };
    for (std::size_t i = 0; i < panels.size(); ++i)
    {
        const Rect content = DrawPanel(draw, layout.Panels[i], titles[i]);
        if (content.IsEmpty())
            continue;
        draw.PushClipRect(content); // panel contents never spill outside their panel
        (this->*panels[i])(ctx, content);
        draw.PopClipRect();
    }

    if (m_showHelp)
        DrawHelp(ctx);
    DrawToast(ctx);
}

void DemoScene::DrawHeader(AppContext& ctx, const Rect& r)
{
    Draw& draw = ctx.Draw;
    draw.DrawGradientRect(r, Color::FromHexValue(0x1B2B4AFF), Color::FromHexValue(0x0A0D14FF), GradientDirection::Horizontal);
    draw.DrawTextShadow("DirectX 11 Rendering Framework", { r.X + draw.Dip(16.0f), r.Center().y },
                        { m_titleFont, Colors::White, TextAlign::Left, TextVAlign::Middle }, Colors::Black.WithAlpha(0.8f),
                        { draw.Dip(2.0f), draw.Dip(2.0f) });
    draw.DrawText(m_showHelp ? "F1 hide help" : "F1 show help", { r.Right() - draw.Dip(16.0f), r.Center().y },
                  { m_bodyFont, kMuted, TextAlign::Right, TextVAlign::Middle });
}

void DemoScene::DrawInfoPanel(AppContext& ctx, const Rect& c)
{
    Draw& draw = ctx.Draw;
    const float lh = m_monoFont ? m_monoFont->GetLineHeight() * 1.15f : draw.Dip(16.0f);
    float y = c.Y;
    for (std::size_t i = 0; i < m_infoLines.size(); ++i)
    {
        const bool isMonitorRow = i > 7;
        const Color color = isMonitorRow && !m_infoLines[i].empty() && m_infoLines[i][0] == '>' ? kAccent
                          : (i == 7 ? kMuted : Colors::LightGray);
        draw.DrawText(m_infoLines[i], { c.X, y }, { m_monoFont, color });
        y += lh;
    }
}

void DemoScene::DrawShapesPanel(AppContext& ctx, const Rect& c)
{
    Draw& draw = ctx.Draw;
    const float cellW = c.Width / 5.0f;
    const float rowH = c.Height / 3.0f;
    const float s = std::min(cellW, rowH) * 0.36f; // half-size of an item
    auto cell = [&](int col, int row) { return Vector2{ c.X + cellW * (static_cast<float>(col) + 0.5f), c.Y + rowH * (static_cast<float>(row) + 0.5f) }; };

    // Row 0: lines of increasing thickness, polyline, arc.
    for (int i = 0; i < 3; ++i)
    {
        const Vector2 p = cell(i, 0);
        const float t = std::pow(2.0f, static_cast<float>(i)) * draw.Dip(1.0f);
        draw.DrawLine({ p.x - s, p.y + s }, { p.x + s, p.y - s }, Colors::White, t);
    }
    {
        const Vector2 p = cell(3, 0);
        const Vector2 zig[] = { { p.x - s, p.y + s * 0.5f }, { p.x - s * 0.5f, p.y - s * 0.5f }, { p.x, p.y + s * 0.5f },
                                { p.x + s * 0.5f, p.y - s * 0.5f }, { p.x + s, p.y + s * 0.5f } };
        draw.DrawPolyline(zig, Colors::Lime, draw.Dip(3.0f));
    }
    {
        const Vector2 p = cell(4, 0);
        const float sweep = kTwoPi * (0.15f + 0.8f * (0.5f + 0.5f * std::sin(m_time * 1.3f)));
        draw.DrawArc(p, s, -kHalfPi, sweep, Colors::Orange, draw.Dip(4.0f));
    }

    // Row 1: rectangles and gradients.
    {
        const Vector2 p = cell(0, 1);
        draw.DrawRect({ p.x - s, p.y - s, 2 * s, 2 * s }, Colors::SkyBlue, draw.Dip(2.0f));
        const Vector2 q = cell(1, 1);
        draw.DrawFilledRect({ q.x - s, q.y - s, 2 * s, 2 * s }, Colors::SkyBlue.WithAlpha(0.6f));
        const Vector2 r = cell(2, 1);
        draw.DrawRoundedRect({ r.x - s, r.y - s, 2 * s, 2 * s }, s * 0.35f, Colors::Pink, draw.Dip(2.0f));
        const Vector2 u = cell(3, 1);
        draw.DrawFilledRoundedRect({ u.x - s, u.y - s, 2 * s, 2 * s }, s * 0.35f, Colors::Pink.WithAlpha(0.75f));
        const Vector2 g = cell(4, 1);
        draw.DrawGradientRect({ g.x - s, g.y - s, 2 * s, 2 * s }, Colors::Red, Colors::Yellow, Colors::Blue, Colors::Green);
    }

    // Row 2: circles, ellipse, triangles, concave star.
    {
        const Vector2 p = cell(0, 2);
        draw.DrawCircle(p, s, Colors::Yellow, draw.Dip(2.0f));
        draw.DrawFilledCircle(p, s * 0.45f, Colors::Yellow.WithAlpha(0.7f));
        const Vector2 e = cell(1, 2);
        draw.DrawFilledEllipse(e, { s, s * 0.55f }, Colors::Teal);
        draw.DrawEllipse(e, { s, s * 0.55f }, Colors::White, draw.Dip(1.5f));
        const Vector2 t = cell(2, 2);
        draw.DrawFilledTriangle({ t.x, t.y - s }, { t.x + s, t.y + s }, { t.x - s, t.y + s }, Colors::Purple);
        draw.DrawTriangle({ t.x, t.y - s }, { t.x + s, t.y + s }, { t.x - s, t.y + s }, Colors::White, draw.Dip(1.5f));

        const Vector2 st = cell(3, 2);
        Vector2 star[10];
        for (int i = 0; i < 10; ++i)
        {
            const float a = -kHalfPi + static_cast<float>(i) * kPi / 5.0f + m_time * 0.4f;
            const float rad = (i % 2 == 0) ? s : s * 0.45f;
            star[i] = { st.x + std::cos(a) * rad, st.y + std::sin(a) * rad };
        }
        draw.DrawFilledPolygon(star, Colors::Orange);
        draw.DrawPolygon(star, Colors::White, draw.Dip(1.5f));

        const Vector2 h = cell(4, 2);
        draw.DrawGradientRect({ h.x - s, h.y - s, 2 * s, s * 0.9f }, Colors::Cyan, Colors::Magenta, GradientDirection::Horizontal);
        draw.DrawGradientRect({ h.x - s, h.y + s * 0.1f, 2 * s, s * 0.9f }, Colors::White, Colors::Black, GradientDirection::Vertical);
    }
}

void DemoScene::DrawTextPanel(AppContext& ctx, const Rect& c)
{
    Draw& draw = ctx.Draw;
    float y = c.Y;
    draw.DrawText("Default font (settings, F/+/-/I/O): The quick brown fox", { c.X, y }, { nullptr, Colors::White });
    y += ctx.Fonts.GetDefaultFont() ? ctx.Fonts.GetDefaultFont()->GetLineHeight() * 1.2f : draw.Dip(20.0f);

    for (const FontSample& sample : m_fontSamples)
    {
        if (!sample.Font) continue;
        draw.DrawText(sample.Label, { c.X, y }, { sample.Font, Colors::LightGray });
        y += sample.Font->GetLineHeight() * 1.1f;
    }

    draw.DrawTextOutlined("Outlined text", { c.X, y }, { m_titleFont, Colors::White }, Colors::Blue, draw.Dip(2.0f));
    draw.DrawTextShadow("Shadow", { c.Right(), y }, { m_titleFont, Colors::Yellow, TextAlign::Right },
                        Colors::Black.WithAlpha(0.9f), { draw.Dip(3.0f), draw.Dip(3.0f) });
    y += m_titleFont ? m_titleFont->GetLineHeight() * 1.15f : draw.Dip(34.0f);

    // Source files are UTF-8 (compiled with /utf-8), so this literal is UTF-8 text.
    draw.DrawText("Unicode: Ελληνικά · Кириллица · 日本語 · 한국어 · العربية · ★ ✓ →", { c.X, y }, { m_bodyFont, Colors::SkyBlue });
    y += m_bodyFont ? m_bodyFont->GetLineHeight() * 1.3f : draw.Dip(20.0f);

    // Opacity, alignment and word wrapping.
    draw.DrawText("Opacity pulse", { c.X, y }, { m_bodyFont, Colors::White.WithAlpha(m_pulse.Value()) });
    draw.DrawText("centered", { c.Center().x, y }, { m_bodyFont, kMuted, TextAlign::Center });
    draw.DrawText("right", { c.Right(), y }, { m_bodyFont, kMuted, TextAlign::Right });
    y += m_bodyFont ? m_bodyFont->GetLineHeight() * 1.3f : draw.Dip(20.0f);
    draw.DrawText("Word wrapping: DirectWrite lays out this paragraph inside the panel width, and every glyph is "
                  "drawn from the shared GPU atlas in the same batch as the shapes.",
                  { c.Center().x, y }, { m_bodyFont, Colors::LightGray, TextAlign::Center, TextVAlign::Top, c.Width });
}

void DemoScene::DrawAnimationPanel(AppContext& ctx, const Rect& c)
{
    Draw& draw = ctx.Draw;
    const float rowH = std::min(c.Height / static_cast<float>(kEasingCount + 1), draw.Dip(26.0f));
    const float labelW = draw.Dip(110.0f);
    const float trackL = c.X + labelW, trackR = c.X + c.Width * 0.58f;

    // Easing curves: dots ping-pong along their tracks.
    for (std::size_t i = 0; i < kEasingCount; ++i)
    {
        const float y = c.Y + rowH * (static_cast<float>(i) + 0.5f);
        draw.DrawText(Easing::Name(m_easings[i]), { c.X, y }, { m_monoFont, kMuted, TextAlign::Left, TextVAlign::Middle });
        draw.DrawLine({ trackL, y + 0.5f }, { trackR, y + 0.5f }, kPanelBorder, 1.0f);
        const float x = Lerp(trackL, trackR, m_easingTweens[i].Value());
        draw.DrawFilledCircle({ x, y }, draw.Dip(6.0f), Color::FromHSV(static_cast<float>(i) * 55.0f, 0.7f, 1.0f));
    }

    // Spring follower in the right-hand area.
    const Rect area = Rect::FromEdges(trackR + draw.Dip(16.0f), c.Y, c.Right(), c.Y + c.Height * 0.62f);
    draw.DrawRect(area, kPanelBorder, 1.0f);
    const Vector2 target{ Lerp(area.Left(), area.Right(), m_spring.Target().x), Lerp(area.Top(), area.Bottom(), m_spring.Target().y) };
    const Vector2 pos{ Lerp(area.Left(), area.Right(), m_spring.Value().x), Lerp(area.Top(), area.Bottom(), m_spring.Value().y) };
    const float cross = draw.Dip(6.0f);
    draw.DrawLine({ target.x - cross, target.y }, { target.x + cross, target.y }, kMuted, 1.0f);
    draw.DrawLine({ target.x, target.y - cross }, { target.x, target.y + cross }, kMuted, 1.0f);
    draw.DrawLine(target, pos, kMuted.WithAlpha(0.4f), 1.0f);
    draw.DrawFilledCircle(pos, draw.Dip(9.0f), Colors::Lime);
    draw.DrawText("Spring", { area.X + draw.Dip(4.0f), area.Y + draw.Dip(2.0f) }, { m_monoFont, kMuted });

    // Color, opacity, size and rotation below.
    const float by = std::max(area.Bottom(), c.Y + rowH * static_cast<float>(kEasingCount)) + draw.Dip(10.0f);
    const float box = std::min(draw.Dip(52.0f), (c.Bottom() - by) * 0.8f);
    if (box <= 0.0f) return;
    float x = c.X;
    draw.DrawFilledRoundedRect({ x, by, box, box }, draw.Dip(6.0f), m_colorTween.Value());
    x += box + draw.Dip(14.0f);
    draw.DrawFilledRoundedRect({ x, by, box, box }, draw.Dip(6.0f), Colors::White.WithAlpha(m_pulse.Value()));
    x += box + draw.Dip(14.0f);
    const Vector2 size = m_grow.Value() * box;
    draw.DrawFilledRoundedRect({ x + (box - size.x) * 0.5f, by + (box - size.y) * 0.5f, size.x, size.y }, draw.Dip(4.0f), Colors::Pink);
    x += box + draw.Dip(14.0f);
    const Vector2 center{ x + box * 0.5f, by + box * 0.5f };
    Vector2 tri[3];
    for (int i = 0; i < 3; ++i)
    {
        const float a = m_time * 1.5f + static_cast<float>(i) * kTwoPi / 3.0f;
        tri[i] = { center.x + std::cos(a) * box * 0.5f, center.y + std::sin(a) * box * 0.5f };
    }
    draw.DrawFilledTriangle(tri[0], tri[1], tri[2], Colors::Orange);
}

void DemoScene::DrawImagesPanel(AppContext& ctx, const Rect& c)
{
    Draw& draw = ctx.Draw;
    const float gap = draw.Dip(10.0f);
    const float size = std::min((c.Width - 3 * gap) / 4.0f, (c.Height - gap - draw.Dip(36.0f)) / 2.0f);
    if (size <= 0.0f) return;
    const float labelH = draw.Dip(16.0f);

    auto slot = [&](int col, int row) {
        return Rect{ c.X + static_cast<float>(col) * (size + gap), c.Y + static_cast<float>(row) * (size + gap + labelH), size, size };
    };
    auto label = [&](const Rect& r, std::string_view text) {
        draw.DrawText(text, { r.Center().x, r.Bottom() + draw.Dip(2.0f) }, { m_monoFont, kMuted, TextAlign::Center });
    };

    // Row 0: transparency over stripes, hue field, plasma with a cropped source, pixel art (point filter).
    {
        const Rect r = slot(0, 0);
        for (int i = 0; i < 4; ++i)
            draw.DrawFilledRect({ r.X, r.Y + r.Height * static_cast<float>(i) / 4.0f, r.Width, r.Height / 4.0f },
                                Color::FromHSV(static_cast<float>(i) * 90.0f, 0.6f, 0.6f));
        if (m_checker) draw.DrawImage(*m_checker, r);
        label(r, "alpha");
    }
    if (m_hues) { const Rect r = slot(1, 0); draw.DrawImage(*m_hues, r); label(r, "generated"); }
    if (m_plasma)
    {
        const Rect r = slot(2, 0);
        const Rect source{ 32.0f + 24.0f * std::sin(m_time), 32.0f + 24.0f * std::cos(m_time), 64.0f, 64.0f };
        draw.DrawImage(*m_plasma, r, 1.0f, &source);
        label(r, "sub-rect");
    }
    if (m_pixelArt) { const Rect r = slot(3, 0); draw.DrawImage(*m_pixelArt, r); label(r, "point x8"); }

    // Row 1: file-loaded BMP, memory-decoded BMP tinted, opacity, missing-file fallback.
    if (m_fileTexture) { const Rect r = slot(0, 1); draw.DrawImage(*m_fileTexture, r); label(r, "file (WIC)"); }
    if (m_memoryTexture)
    {
        const Rect r = slot(1, 1);
        draw.DrawImageTinted(*m_memoryTexture, r, m_colorTween.Value());
        label(r, "memory, tinted");
    }
    if (m_plasma) { const Rect r = slot(2, 1); draw.DrawImage(*m_plasma, r, m_pulse.Value()); label(r, "opacity"); }
    if (m_missing) { const Rect r = slot(3, 1); draw.DrawImage(*m_missing, r); label(r, "missing file"); }
}

void DemoScene::Draw3DPanel(AppContext& ctx, const Rect& c)
{
    Draw& draw = ctx.Draw;
    Renderer& renderer = ctx.Renderer;
    Camera& camera = ctx.Camera;

    // The 3D view uses this panel as its viewport (offset + own aspect ratio).
    const Viewport vp{ std::floor(c.X), std::floor(c.Y), std::floor(c.Width), std::floor(c.Height), 0.0f, 1.0f };
    if (!vp.IsValid()) return;
    camera.SetViewport(vp);
    camera.SetPosition({ std::sin(m_orbitAngle) * m_cameraDistance, m_cameraDistance * 0.45f, -std::cos(m_orbitAngle) * m_cameraDistance });
    camera.LookAt({ 0.0f, 0.5f, 0.0f });
    const Matrix4x4& viewProj = camera.GetViewProjection();
    const Matrix4x4 cubeWorld = Matrix4x4::RotationYawPitchRoll(m_time * 0.6f, 0.0f, 0.0f) * Matrix4x4::Translation({ 0.0f, 1.0f, 0.0f });
    const Matrix4x4 cubeWVP = cubeWorld * viewProj;

    // GPU pass: submit queued 2D first (panel background), then draw 3D on top.
    draw.Flush();
    if (m_sceneVB && m_shader3D && m_shader3D->IsValid())
    {
        renderer.SetViewport(vp);
        renderer.ClearDepth();
        renderer.SetShader(m_shader3D);
        renderer.SetTopology(D3D11_PRIMITIVE_TOPOLOGY_LINELIST);
        renderer.SetVertexBuffer(m_sceneVB.Get(), sizeof(SceneVertex));
        renderer.SetBlendMode(BlendMode::Premultiplied);
        renderer.SetDepthMode(DepthMode::ReadWrite);
        renderer.SetRasterizerMode(RasterizerMode::CullNone);
        renderer.SetConstantBuffer(0, m_sceneCB.Get(), true, false);

        SceneConstants k{ viewProj.Transposed(), { 1.0f, 1.0f, 1.0f, 1.0f } };
        m_sceneCB.Update(renderer, k);
        renderer.Draw(m_staticVertexCount, 0);
        k.WorldViewProjection = cubeWVP.Transposed();
        m_sceneCB.Update(renderer, k);
        renderer.Draw(m_cubeCount, m_cubeFirst);
        renderer.SetDepthMode(DepthMode::Disabled);
    }

    // CPU pass: project the same corners with WorldToScreen and mark them.
    // Red squares sitting exactly on the cyan cube corners verify the math.
    WorldToScreenBatch(m_cubeCorners.data(), m_cubeCorners.size(), cubeWVP.Load(), vp, m_cornerResults.data());
    const float mk = draw.Dip(4.0f);
    for (std::size_t i = 0; i < m_cornerResults.size(); ++i)
    {
        const ProjectionResult& r = m_cornerResults[i];
        if (!r.IsOnScreen()) continue;
        draw.DrawRect({ r.Screen.x - mk, r.Screen.y - mk, 2 * mk, 2 * mk }, Colors::Red, 1.5f);
        static constexpr std::array<std::string_view, 8> names = { "P0", "P1", "P2", "P3", "P4", "P5", "P6", "P7" };
        draw.DrawText(names[i], { r.Screen.x + mk * 1.5f, r.Screen.y - mk * 3.0f }, { m_monoFont, Colors::Red });
    }

    // Axis labels.
    const std::array<std::pair<Vector3, std::string_view>, 3> axes = { { { { 5.4f, 0, 0 }, "X" }, { { 0, 5.4f, 0 }, "Y" }, { { 0, 0, 5.4f }, "Z" } } };
    for (const auto& [p, name] : axes)
    {
        const ProjectionResult r = WorldToScreen(p, viewProj, vp);
        if (r.IsVisible())
            draw.DrawText(name, r.Screen, { m_bodyFont, Colors::White, TextAlign::Center, TextVAlign::Middle });
    }

    // Far probes: visible ones get a diamond; others an edge indicator pointing at them.
    WorldToScreenBatch(m_probes.data(), m_probes.size(), viewProj.Load(), vp, m_probeResults.data());
    const Vector2 center{ vp.TopLeftX + vp.Width * 0.5f, vp.TopLeftY + vp.Height * 0.5f };
    for (const ProjectionResult& r : m_probeResults)
    {
        if (r.IsOnScreen())
        {
            const float d = draw.Dip(6.0f);
            const Vector2 diamond[4] = { { r.Screen.x, r.Screen.y - d }, { r.Screen.x + d, r.Screen.y }, { r.Screen.x, r.Screen.y + d }, { r.Screen.x - d, r.Screen.y } };
            draw.DrawFilledPolygon(diamond, Colors::Yellow);
            continue;
        }
        if (r.Status != ProjectionStatus::OffScreen && r.Status != ProjectionStatus::BehindCamera)
            continue;
        Vector2 dir = r.Screen - center;
        if (dir.LengthSquared() < 1e-6f) dir = { 0.0f, 1.0f };
        dir = dir.Normalized();
        const float margin = draw.Dip(14.0f);
        const float tx = dir.x != 0.0f ? (vp.Width * 0.5f - margin) / std::fabs(dir.x) : 1e9f;
        const float ty = dir.y != 0.0f ? (vp.Height * 0.5f - margin) / std::fabs(dir.y) : 1e9f;
        const Vector2 tip = center + dir * std::max(0.0f, std::min(tx, ty));
        const Vector2 side = dir.Perpendicular() * draw.Dip(6.0f);
        const Color col = r.Status == ProjectionStatus::BehindCamera ? Colors::Orange : Colors::Yellow;
        draw.DrawFilledTriangle(tip + dir * draw.Dip(8.0f), tip + side, tip - side, col);
    }

    // Numeric readout for P7 (refreshed 10x per second to keep text layouts cached).
    m_readoutTimer += ctx.Time.DeltaSeconds();
    if (m_readoutTimer > 0.1f || m_projectionReadout.empty())
    {
        m_readoutTimer = 0.0f;
        const Vector3 world = cubeWorld.TransformPoint(m_cubeCorners[7]);
        const ProjectionResult& r = m_cornerResults[7];
        m_projectionReadout = std::format("P7 world ({:.2f}, {:.2f}, {:.2f}) -> screen ({:.1f}, {:.1f})  depth {:.4f}  w {:.2f}",
                                          world.x, world.y, world.z, r.Screen.x, r.Screen.y, r.Depth, r.ClipW);
    }
    draw.DrawText(m_projectionReadout, { c.X, c.Bottom() }, { m_monoFont, Colors::LightGray, TextAlign::Left, TextVAlign::Bottom });
    draw.DrawText("Arrows: orbit speed / distance   C: projection", { c.X, c.Y }, { m_monoFont, kMuted });
}

void DemoScene::DrawHelp(AppContext& ctx)
{
    Draw& draw = ctx.Draw;
    static constexpr std::array<std::pair<std::string_view, std::string_view>, 18> keys = { {
        { "F1", "toggle this help" },
        { "M / Shift+M", "next / previous monitor" },
        { "W", "cycle window mode" },
        { "Alt+Enter", "windowed <-> borderless" },
        { "R / N", "cycle resolution / native resolution" },
        { "V / T", "VSync / target FPS" },
        { "A", "anti-aliasing (MSAA)" },
        { "B / G", "swap-chain buffers / tearing" },
        { "F", "cycle font family" },
        { "+ / -", "font size" },
        { "I / O / L", "italic / bold / font AA" },
        { "C, Up/Down", "projection, field of view" },
        { "Left/Right, wheel", "orbit speed, camera distance" },
        { "P", "performance overlay" },
        { "K", "background color" },
        { "F5", "reload shaders" },
        { "Ctrl+S / F9", "save / reset settings" },
        { "Esc", "quit" },
    } };
    const float lh = m_bodyFont ? m_bodyFont->GetLineHeight() * 1.15f : draw.Dip(18.0f);
    const float w = draw.Dip(440.0f), h = lh * static_cast<float>(keys.size()) + draw.Dip(56.0f);
    const Vector2 screen = draw.GetScreenSize();
    const Rect r{ std::floor((screen.x - w) * 0.5f), std::floor((screen.y - h) * 0.5f), w, h };
    draw.DrawFilledRoundedRect(r, draw.Dip(10.0f), Colors::Black.WithAlpha(0.85f));
    draw.DrawRoundedRect(r, draw.Dip(10.0f), kAccent, 1.5f);
    draw.DrawText("Controls", { r.X + draw.Dip(18.0f), r.Y + draw.Dip(12.0f) }, { m_headerFont, kAccent });
    float y = r.Y + draw.Dip(44.0f);
    for (const auto& [key, action] : keys)
    {
        draw.DrawText(key, { r.X + draw.Dip(18.0f), y }, { m_monoFont, Colors::White });
        draw.DrawText(action, { r.X + draw.Dip(170.0f), y }, { m_bodyFont, Colors::LightGray });
        y += lh;
    }
}

void DemoScene::DrawToast(AppContext& ctx)
{
    const float opacity = m_toastOpacity.Value();
    if (m_toast.empty() || opacity <= 0.0f)
        return;
    Draw& draw = ctx.Draw;
    const TextMetrics m = draw.MeasureText(m_toast, m_headerFont);
    const Vector2 screen = draw.GetScreenSize();
    const float pad = draw.Dip(12.0f);
    const Rect r{ std::floor((screen.x - m.Width) * 0.5f - pad), std::floor(screen.y - draw.Dip(80.0f)), m.Width + 2 * pad, m.Height + pad };
    draw.SetOpacity(opacity);
    draw.DrawFilledRoundedRect(r, draw.Dip(8.0f), kPanelFill);
    draw.DrawRoundedRect(r, draw.Dip(8.0f), kAccent, 1.0f);
    draw.DrawText(m_toast, r.Center(), { m_headerFont, Colors::White, TextAlign::Center, TextVAlign::Middle });
    draw.SetOpacity(1.0f);
}

void DemoScene::ShowToast(std::string text)
{
    m_toast = std::move(text);
    m_toastOpacity = OpacityTransition(1.0f, 0.0f, 2.5f, Easing::Type::EaseInCubic);
    m_infoTimer = 1e9f; // refresh the info panel right away
}

// ---- Input ----------------------------------------------------------------------------

void DemoScene::OnKey(AppContext& ctx, std::uint32_t vk, bool down, bool repeat)
{
    if (!down)
        return;
    Settings& settings = ctx.Settings;
    const AppSettings& s = settings.GetSettings();
    const bool ctrl = KeyHeld(VK_CONTROL), shift = KeyHeld(VK_SHIFT);

    // Repeatable keys.
    switch (vk)
    {
    case VK_OEM_PLUS: case VK_ADD:
    case VK_OEM_MINUS: case VK_SUBTRACT:
    {
        FontSettings f = s.Font;
        f.Size = std::clamp(f.Size + ((vk == VK_OEM_PLUS || vk == VK_ADD) ? 1.0f : -1.0f), 6.0f, 72.0f);
        settings.SetFont(f);
        ShowToast(std::format("Font size {}", f.Size));
        return;
    }
    case VK_UP: case VK_DOWN:
        settings.Update([&](AppSettings& a) { a.Camera.FieldOfView = std::clamp(a.Camera.FieldOfView + (vk == VK_UP ? 5.0f : -5.0f), 10.0f, 170.0f); });
        ShowToast(std::format("Field of view {} deg", settings.GetSettings().Camera.FieldOfView));
        return;
    case VK_LEFT: case VK_RIGHT:
        m_orbitSpeed = std::clamp(m_orbitSpeed + (vk == VK_RIGHT ? 0.1f : -0.1f), -2.0f, 2.0f);
        return;
    default:
        break;
    }
    if (repeat)
        return;

    switch (vk)
    {
    case VK_ESCAPE: ctx.App.RequestExit(); break;
    case VK_F1: m_showHelp = !m_showHelp; break;
    case 'M':
    {
        const int count = static_cast<int>(ctx.Monitors.GetCount());
        if (count == 0) break;
        const MonitorInfo* current = ctx.Monitors.GetMonitorForWindow(ctx.Window.GetHandle());
        const int index = ((current ? current->Index : 0) + (shift ? count - 1 : 1)) % count;
        ctx.App.SelectMonitor(index);
        if (const MonitorInfo* m = ctx.Monitors.GetMonitor(index))
            ShowToast(std::format("Monitor [{}] {}", index, m->Name));
        break;
    }
    case 'W':
    {
        const auto it = std::find(kModes.begin(), kModes.end(), s.Window.Mode);
        const WindowMode next = kModes[(static_cast<std::size_t>(it - kModes.begin()) + 1) % kModes.size()];
        settings.SetWindowMode(next);
        ShowToast(std::format("Window mode: {}", ToString(next)));
        break;
    }
    case 'R':
    {
        std::size_t i = 0;
        while (i < kResolutions.size() && !(kResolutions[i][0] == s.Window.Width && kResolutions[i][1] == s.Window.Height)) ++i;
        const auto& res = kResolutions[(i + 1) % kResolutions.size()];
        settings.SetResolution(res[0], res[1]);
        ShowToast(std::format("Resolution {}x{}", res[0], res[1]));
        break;
    }
    case 'N':
        settings.Update([](AppSettings& a) { a.Window.UseNativeResolution = !a.Window.UseNativeResolution; });
        ShowToast(settings.GetSettings().Window.UseNativeResolution ? "Native resolution" : "Custom resolution");
        break;
    case 'V':
        settings.SetVSync(!s.Rendering.VSync);
        ShowToast(settings.GetSettings().Rendering.VSync ? "VSync on" : "VSync off");
        break;
    case 'T':
    {
        std::size_t i = 0;
        while (i < kFpsTargets.size() && kFpsTargets[i] != s.Rendering.TargetFPS) ++i;
        const int fps = kFpsTargets[(i + 1) % kFpsTargets.size()];
        settings.SetTargetFPS(fps);
        ShowToast(fps ? std::format("Target {} FPS", fps) : std::string("Unlimited FPS"));
        break;
    }
    case 'A':
        settings.SetAntiAliasing(!s.Rendering.AntiAliasing);
        ShowToast(settings.GetSettings().Rendering.AntiAliasing ? "Anti-aliasing on" : "Anti-aliasing off");
        break;
    case 'B':
        settings.Update([](AppSettings& a) { a.Rendering.BufferCount = a.Rendering.BufferCount >= 4 ? 2 : a.Rendering.BufferCount + 1; });
        ShowToast(std::format("{} swap-chain buffers", settings.GetSettings().Rendering.BufferCount));
        break;
    case 'G':
        settings.Update([](AppSettings& a) { a.Rendering.AllowTearing = !a.Rendering.AllowTearing; });
        ShowToast(settings.GetSettings().Rendering.AllowTearing ? "Tearing allowed" : "Tearing disabled");
        break;
    case 'F':
        if (!m_fontFamilies.empty())
        {
            m_fontFamilyIndex = (m_fontFamilyIndex + 1) % m_fontFamilies.size();
            FontSettings f = s.Font;
            f.Family = m_fontFamilies[m_fontFamilyIndex];
            settings.SetFont(f);
            ShowToast("Font: " + f.Family);
        }
        break;
    case 'I': { FontSettings f = s.Font; f.Italic = !f.Italic; settings.SetFont(f); ShowToast(f.Italic ? "Italic" : "Upright"); break; }
    case 'O': { FontSettings f = s.Font; f.Weight = f.Weight >= 600 ? 400 : 700; settings.SetFont(f); ShowToast(f.Weight >= 600 ? "Bold" : "Regular"); break; }
    case 'L': { FontSettings f = s.Font; f.AntiAliasing = !f.AntiAliasing; settings.SetFont(f); ShowToast(f.AntiAliasing ? "Font AA on" : "Font AA off"); break; }
    case 'C':
        settings.Update([](AppSettings& a) {
            a.Camera.Projection = a.Camera.Projection == ProjectionType::Perspective ? ProjectionType::Orthographic : ProjectionType::Perspective;
        });
        ShowToast(std::format("Projection: {}", ToString(settings.GetSettings().Camera.Projection)));
        break;
    case 'P':
    {
        const bool on = !(s.Performance.ShowFPS || s.Performance.ShowFrameTime || s.Performance.ShowStatistics);
        settings.Update([on](AppSettings& a) { a.Performance.ShowFPS = a.Performance.ShowFrameTime = a.Performance.ShowStatistics = on; });
        break;
    }
    case 'K':
    {
        std::size_t i = 0;
        while (i < kBackgrounds.size() && kBackgrounds[i] != s.Window.BackgroundColor) ++i;
        const Color next = kBackgrounds[(i + 1) % kBackgrounds.size()];
        settings.SetBackgroundColor(next);
        ShowToast("Background " + next.ToHex(false));
        break;
    }
    case VK_F5:
        ShowToast(std::format("Reloaded {} shaders", ctx.Shaders.ReloadAll()));
        break;
    case 'S':
        if (ctrl) ShowToast(settings.SaveSettings() ? "Settings saved" : "Saving settings failed");
        break;
    case VK_F9:
        settings.ResetSettings();
        ShowToast("Settings reset to defaults");
        break;
    default:
        break;
    }
}

void DemoScene::OnMouseWheel(AppContext& /*ctx*/, float delta)
{
    m_cameraDistance = std::clamp(m_cameraDistance - delta * 1.0f, 3.0f, 40.0f);
}

void DemoScene::OnShutdown(AppContext& ctx)
{
    ctx.Renderer.RemoveDeviceListener(this);
    m_renderer = nullptr;
    OnDeviceLost();
}
}
