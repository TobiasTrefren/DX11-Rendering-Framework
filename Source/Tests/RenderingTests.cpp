// RenderingTests.cpp: Color, 2D tessellation and string conversion (portable),
// plus an end-to-end GPU test on Windows: the full Renderer/Draw/Font/Texture
// stack renders into an offscreen target on the WARP software rasterizer, and
// the pixels are read back and verified.

#include "TestFramework.h"

#include "../Core/StringUtils.h"
#include "../Rendering/Color.h"
#include "../Rendering/Geometry.h"

#include <array>

using namespace Gfx;

namespace
{
    bool ColorNear(const Color& a, const Color& b, float eps = 1.0f / 255.0f)
    {
        return std::fabs(a.r - b.r) <= eps && std::fabs(a.g - b.g) <= eps && std::fabs(a.b - b.b) <= eps &&
               std::fabs(a.a - b.a) <= eps;
    }

    // Sum of triangle areas of the indices appended to `mesh`.
    float TriangulatedArea(const MeshBuffers& mesh)
    {
        float area = 0.0f;
        for (std::size_t i = 0; i + 2 < mesh.Indices.size(); i += 3)
        {
            const Vector2& a = mesh.Vertices[mesh.Indices[i]].Position;
            const Vector2& b = mesh.Vertices[mesh.Indices[i + 1]].Position;
            const Vector2& c = mesh.Vertices[mesh.Indices[i + 2]].Position;
            area += std::fabs(Cross(b - a, c - a)) * 0.5f;
        }
        return area;
    }

    bool IndicesInRange(const MeshBuffers& mesh)
    {
        for (const std::uint32_t i : mesh.Indices)
            if (i >= mesh.Vertices.size())
                return false;
        return mesh.Indices.size() % 3 == 0;
    }
}

// ---- Color ---------------------------------------------------------------------

TEST_CASE("Color: hex parsing (all forms) and rejection of malformed input")
{
    CHECK(ColorNear(*Color::FromHex("#FF8000"), { 1.0f, 128 / 255.0f, 0.0f, 1.0f }));
    CHECK(ColorNear(*Color::FromHex("ff800080"), { 1.0f, 128 / 255.0f, 0.0f, 128 / 255.0f }));
    CHECK(ColorNear(*Color::FromHex("#F80"), *Color::FromHex("#FF8800")));
    CHECK(ColorNear(*Color::FromHex("#F808"), *Color::FromHex("#FF880088")));
    CHECK(ColorNear(*Color::FromHex("#000000FF"), Colors::Black));
    CHECK(!Color::FromHex("").has_value());
    CHECK(!Color::FromHex("#12345").has_value());
    CHECK(!Color::FromHex("#GG0000").has_value());
    CHECK(!Color::FromHex("#1234567890").has_value());
}

TEST_CASE("Color: hex round trip and packed byte order")
{
    const Color c = Color::FromRGBA8(18, 52, 86, 120);
    CHECK(c.ToHex() == "#12345678");
    CHECK(c.ToHex(false) == "#123456");
    CHECK(ColorNear(*Color::FromHex(c.ToHex()), c));
    // R in the lowest byte: matches DXGI_FORMAT_R8G8B8A8_UNORM in memory.
    CHECK(c.ToRGBA8Packed() == (18u | (52u << 8) | (86u << 16) | (120u << 24)));
    CHECK(Color(2.0f, -1.0f, 0.5f, 1.0f).ToRGBA8Packed() == (255u | (0u << 8) | (128u << 16) | (255u << 24)));
    CHECK(Color::FromHexValue(0x11223344u) == Color::FromRGBA8(0x11, 0x22, 0x33, 0x44));
}

TEST_CASE("Color: HSV conversion round trips")
{
    CHECK(ColorNear(Color::FromHSV(0, 1, 1), Colors::Red));
    CHECK(ColorNear(Color::FromHSV(120, 1, 1), Colors::Green));
    CHECK(ColorNear(Color::FromHSV(240, 1, 1), Colors::Blue));
    CHECK(ColorNear(Color::FromHSV(360, 1, 1), Colors::Red)); // hue wraps
    CHECK(ColorNear(Color::FromHSV(-120, 1, 1), Colors::Blue));
    for (float h = 0.0f; h < 360.0f; h += 17.0f)
    {
        const Color c = Color::FromHSV(h, 0.6f, 0.8f, 0.5f);
        const HSV back = c.ToHSV();
        CHECK_NEAR(back.H, h, 0.05f);
        CHECK_NEAR(back.S, 0.6f, 1e-4f);
        CHECK_NEAR(back.V, 0.8f, 1e-4f);
        CHECK_NEAR(back.A, 0.5f, 1e-6f);
    }
    CHECK(Colors::Gray.ToHSV().S == 0.0f); // achromatic
}

TEST_CASE("Color: opacity, brightness, saturation, hue shift")
{
    CHECK_NEAR(Colors::Red.WithOpacity(0.5f).a, 0.5f, 1e-6f);
    CHECK_NEAR(Colors::Red.WithAlpha(0.5f).WithOpacity(0.5f).a, 0.25f, 1e-6f);
    CHECK(ColorNear(Colors::Red.AdjustBrightness(0.5f), { 0.5f, 0.0f, 0.0f, 1.0f }));
    CHECK(ColorNear(Color(0.5f, 0, 0).AdjustBrightness(4.0f), Colors::Red)); // clamped at V = 1
    const Color gray = Colors::Orange.AdjustSaturation(0.0f);
    CHECK(gray.r == gray.g && gray.g == gray.b);
    CHECK(ColorNear(Colors::Red.ShiftHue(120.0f), Colors::Green));
    CHECK(ColorNear(Color(0.2f, 0.4f, 0.6f).Premultiplied(), Color(0.2f, 0.4f, 0.6f)));
    CHECK(ColorNear(Color(1.0f, 0.5f, 0.0f, 0.5f).Premultiplied(), { 0.5f, 0.25f, 0.0f, 0.5f }));
}

TEST_CASE("Color: interpolation and blending")
{
    CHECK(ColorNear(Lerp(Colors::Black, Colors::White, 0.5f), { 0.5f, 0.5f, 0.5f, 1.0f }));
    // HSV interpolation takes the short hue path: red (0) -> blue (240) passes magenta (300).
    CHECK_NEAR(LerpHSV(Colors::Red, Colors::Blue, 0.5f).ToHSV().H, 300.0f, 0.5f);
    CHECK(ColorNear(Blend(Colors::Red, Colors::Blue), Colors::Red));                       // opaque source wins
    CHECK(ColorNear(Blend(Colors::Red.WithAlpha(0.0f), Colors::Blue), Colors::Blue));      // invisible source
    CHECK(ColorNear(Blend(Colors::White.WithAlpha(0.5f), Colors::Black), { 0.5f, 0.5f, 0.5f, 1.0f }));
    CHECK(Blend(Colors::Transparent, Colors::Transparent) == Colors::Transparent);
}

TEST_CASE("Color: gradient sampling and generation")
{
    const GradientStop stops[] = { { 0.0f, Colors::Black }, { 0.5f, Colors::Red }, { 1.0f, Colors::White } };
    CHECK(ColorNear(SampleGradient(stops, -1.0f), Colors::Black));
    CHECK(ColorNear(SampleGradient(stops, 0.25f), { 0.5f, 0.0f, 0.0f, 1.0f }));
    CHECK(ColorNear(SampleGradient(stops, 0.75f), { 1.0f, 0.5f, 0.5f, 1.0f }));
    CHECK(ColorNear(SampleGradient(stops, 2.0f), Colors::White));
    CHECK(SampleGradient({}, 0.5f) == Colors::Transparent);
    std::array<Color, 5> out{};
    GenerateGradient(stops, out);
    CHECK(ColorNear(out.front(), Colors::Black));
    CHECK(ColorNear(out[2], Colors::Red));
    CHECK(ColorNear(out.back(), Colors::White));
}

// ---- Geometry --------------------------------------------------------------------

TEST_CASE("Geometry: rectangles, lines and triangles")
{
    MeshBuffers mesh;
    Geometry::AddFilledRect(mesh, { 10, 20, 30, 40 }, { 0.5f, 0.5f }, 0xFFFFFFFFu);
    CHECK(mesh.Vertices.size() == 4 && mesh.Indices.size() == 6);
    CHECK_NEAR(TriangulatedArea(mesh), 1200.0f, 1e-3f);

    mesh.Clear();
    Geometry::AddLine(mesh, { 0, 0 }, { 10, 0 }, 2.0f, {}, 0u);
    CHECK_NEAR(TriangulatedArea(mesh), 20.0f, 1e-4f);
    float minY = 1e9f, maxY = -1e9f;
    for (const DrawVertex& v : mesh.Vertices) { minY = std::min(minY, v.Position.y); maxY = std::max(maxY, v.Position.y); }
    CHECK_NEAR(minY, -1.0f, 1e-5f);
    CHECK_NEAR(maxY, 1.0f, 1e-5f);

    mesh.Clear();
    Geometry::AddLine(mesh, { 5, 5 }, { 5, 5 }, 3.0f, {}, 0u); // degenerate: nothing
    Geometry::AddLine(mesh, { 0, 0 }, { 5, 5 }, 0.0f, {}, 0u); // zero thickness: nothing
    CHECK(mesh.Vertices.empty());

    Geometry::AddTriangle(mesh, { 0, 0 }, { 4, 0 }, { 0, 3 }, {}, 7u);
    CHECK_NEAR(TriangulatedArea(mesh), 6.0f, 1e-5f);
    CHECK(mesh.Vertices[0].Color == 7u);

    mesh.Clear();
    Geometry::AddTexturedRect(mesh, { 0, 0, 2, 2 }, { 0.25f, 0.5f, 0.5f, 0.25f }, 0u);
    CHECK(mesh.Vertices[0].UV == Vector2(0.25f, 0.5f));
    CHECK(mesh.Vertices[2].UV == Vector2(0.75f, 0.75f));
}

TEST_CASE("Geometry: polyline joins keep constant thickness")
{
    MeshBuffers mesh;
    const Vector2 square[] = { { 0, 0 }, { 10, 0 }, { 10, 10 }, { 0, 10 } };
    Geometry::AddPolyline(mesh, square, true, 2.0f, {}, 0u);
    CHECK(IndicesInRange(mesh));
    CHECK(mesh.Vertices.size() == 8);   // two per corner
    CHECK(mesh.Indices.size() == 24);   // two triangles per edge
    // Mitered closed square of thickness 2: outer 12x12 minus inner 8x8.
    CHECK_NEAR(TriangulatedArea(mesh), 144.0f - 64.0f, 1e-3f);

    mesh.Clear();
    const Vector2 open[] = { { 0, 0 }, { 10, 0 }, { 10, 0 }, { 10, 10 } }; // duplicate point skipped
    Geometry::AddPolyline(mesh, open, false, 2.0f, {}, 0u);
    CHECK(IndicesInRange(mesh));
    CHECK(mesh.Vertices.size() == 6);

    mesh.Clear();
    const Vector2 spike[] = { { 0, 0 }, { 100, 0 }, { 0, 1 } }; // very sharp turn: miter clamped
    Geometry::AddPolyline(mesh, spike, false, 2.0f, {}, 0u);
    for (const DrawVertex& v : mesh.Vertices)
        CHECK(v.Position.x <= 100.0f + 4.0f + 1e-3f);
}

TEST_CASE("Geometry: ear clipping handles concave polygons of both windings")
{
    // An L-shape (concave), area 3 unit squares.
    const Vector2 lshape[] = { { 0, 0 }, { 2, 0 }, { 2, 1 }, { 1, 1 }, { 1, 2 }, { 0, 2 } };
    std::vector<std::uint32_t> scratch;
    MeshBuffers mesh;
    CHECK(Geometry::AddPolygonFill(mesh, lshape, {}, 0u, scratch));
    CHECK(IndicesInRange(mesh));
    CHECK(mesh.Indices.size() == 3 * 4); // n - 2 triangles
    CHECK_NEAR(TriangulatedArea(mesh), 3.0f, 1e-4f);

    // Reversed winding gives the same area.
    Vector2 reversed[6];
    for (int i = 0; i < 6; ++i) reversed[i] = lshape[5 - i];
    mesh.Clear();
    CHECK(Geometry::AddPolygonFill(mesh, reversed, {}, 0u, scratch));
    CHECK_NEAR(TriangulatedArea(mesh), 3.0f, 1e-4f);

    // 5-pointed star (concave): triangulated area equals the shoelace area.
    Vector2 star[10];
    for (int i = 0; i < 10; ++i)
    {
        const float a = -kHalfPi + static_cast<float>(i) * kPi / 5.0f;
        const float r = (i % 2 == 0) ? 50.0f : 20.0f;
        star[i] = { std::cos(a) * r, std::sin(a) * r };
    }
    mesh.Clear();
    CHECK(Geometry::AddPolygonFill(mesh, star, {}, 0u, scratch));
    CHECK_NEAR(TriangulatedArea(mesh), std::fabs(Geometry::SignedArea(star)), 1e-2f);

    // Degenerate input emits nothing.
    const Vector2 line[] = { { 0, 0 }, { 1, 1 }, { 2, 2 } };
    mesh.Clear();
    CHECK(!Geometry::AddPolygonFill(mesh, line, {}, 0u, scratch));
    CHECK(mesh.Indices.empty());
}

TEST_CASE("Geometry: arcs, circles and rounded rectangles")
{
    CHECK(Geometry::SegmentsForRadius(1.0f) >= 12u);
    CHECK(Geometry::SegmentsForRadius(500.0f) > Geometry::SegmentsForRadius(10.0f));
    CHECK(Geometry::SegmentsForRadius(100.0f, kHalfPi) < Geometry::SegmentsForRadius(100.0f));
    CHECK(Geometry::SegmentsForRadius(1e9f) <= 512u);
    CHECK(Geometry::SegmentsForRadius(0.0f) == 1u);

    std::vector<Vector2> pts;
    Geometry::AppendArcPoints(pts, { 0, 0 }, { 10, 10 }, 0.0f, kHalfPi, 4, true);
    CHECK(pts.size() == 5);
    CHECK(NearlyEqual(pts.front(), Vector2(10, 0), 1e-4f));
    CHECK(NearlyEqual(pts.back(), Vector2(0, 10), 1e-4f)); // +angle is clockwise on a y-down screen
    for (const Vector2& p : pts)
        CHECK_NEAR(p.Length(), 10.0f, 1e-4f);

    // A finely tessellated filled circle approaches pi r^2.
    pts.clear();
    const std::uint32_t seg = Geometry::SegmentsForRadius(100.0f);
    Geometry::AppendArcPoints(pts, { 0, 0 }, { 100, 100 }, 0.0f, kTwoPi, seg, false);
    MeshBuffers mesh;
    const Vector2 center{ 0, 0 };
    Geometry::AddConvexFill(mesh, pts, {}, 0u, &center, 0u);
    CHECK(IndicesInRange(mesh));
    CHECK_NEAR(TriangulatedArea(mesh), kPi * 100.0f * 100.0f, kPi * 100.0f * 100.0f * 0.002f);

    pts.clear();
    Geometry::AppendRoundedRectPoints(pts, { 0, 0, 100, 50 }, 10.0f);
    float minX = 1e9f, maxX = -1e9f, minY = 1e9f, maxY = -1e9f;
    for (const Vector2& p : pts)
    {
        minX = std::min(minX, p.x); maxX = std::max(maxX, p.x);
        minY = std::min(minY, p.y); maxY = std::max(maxY, p.y);
    }
    CHECK_NEAR(minX, 0.0f, 1e-3f); CHECK_NEAR(maxX, 100.0f, 1e-3f);
    CHECK_NEAR(minY, 0.0f, 1e-3f); CHECK_NEAR(maxY, 50.0f, 1e-3f);
    CHECK(Geometry::SignedArea(pts) > 0.0f); // clockwise on screen
    CHECK_NEAR(Geometry::SignedArea(pts), 100.0f * 50.0f - (4.0f - kPi) * 100.0f, 2.0f);

    pts.clear();
    Geometry::AppendRoundedRectPoints(pts, { 0, 0, 10, 10 }, 0.0f);
    CHECK(pts.size() == 4);
}

// ---- String conversion -------------------------------------------------------------

TEST_CASE("StringUtils: UTF-8 <-> wide round trips including astral planes")
{
    const std::string text = "A\xC3\xA9\xE6\x97\xA5\xF0\x9F\x98\x80"; // A é 日 😀
    const std::wstring wide = Utf8ToWide(text);
    CHECK(WideToUtf8(wide) == text);
    if constexpr (sizeof(wchar_t) == 2)
        CHECK(wide.size() == 5); // the emoji is a surrogate pair in UTF-16
    else
        CHECK(wide.size() == 4);

    CHECK(Utf8ToWide("").empty());
    CHECK(WideToUtf8(Utf8ToWide("\xFF")) == "\xEF\xBF\xBD");         // invalid byte -> U+FFFD
    CHECK(WideToUtf8(Utf8ToWide("\xC0\xAF")) == "\xEF\xBF\xBD");     // overlong encoding rejected
    CHECK(WideToUtf8(Utf8ToWide("\xE6\x97")) == "\xEF\xBF\xBD");     // truncated sequence
    CHECK(ToLowerAscii("Hello.PNG") == "hello.png");

    std::wstring reused;
    reused.reserve(64);
    Utf8ToWide("abc", reused);
    CHECK(reused == L"abc");
}

// ---- GPU end-to-end (Windows) ---------------------------------------------------------

#if defined(_WIN32)
#include "../Core/Win32.h"
#include "../Rendering/Draw.h"

#include <objbase.h>

namespace
{
    std::filesystem::path ExecutableDirectory()
    {
        wchar_t buffer[MAX_PATH] = {};
        GetModuleFileNameW(nullptr, buffer, MAX_PATH);
        return std::filesystem::path(buffer).parent_path();
    }

    // BGRA8 pixel -> Color.
    Color PixelAt(const std::vector<std::uint32_t>& px, std::uint32_t width, std::uint32_t x, std::uint32_t y)
    {
        const std::uint32_t v = px[static_cast<std::size_t>(y) * width + x];
        return Color::FromRGBA8(static_cast<std::uint8_t>((v >> 16) & 0xFF), static_cast<std::uint8_t>((v >> 8) & 0xFF),
                                static_cast<std::uint8_t>(v & 0xFF), static_cast<std::uint8_t>(v >> 24));
    }
}

TEST_CASE("GPU: shapes, blending, text and images render correctly (WARP, offscreen)")
{
    const HRESULT com = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    const std::filesystem::path shaderDir = ExecutableDirectory() / "Assets" / "Shaders";
    CHECK(std::filesystem::exists(shaderDir / "Draw2D.hlsl"));
    {
        constexpr std::uint32_t W = 128, H = 64;
        Renderer renderer;
        RendererDesc desc;
        desc.Window = nullptr;          // offscreen target
        desc.Width = W;
        desc.Height = H;
        desc.UseWarp = true;            // deterministic software rasterizer
        desc.AntiAliasing = false;      // exact edge pixels
        desc.DebugLayer = false;
        CHECK(renderer.Initialize(desc));

        ShaderManager shaders(renderer, shaderDir);
        TextureManager textures(renderer, ExecutableDirectory());
        CHECK(textures.Initialize());
        FontManager fonts(renderer);
        CHECK(fonts.Initialize(1.0f));
        Draw draw(renderer, shaders, textures, fonts);
        CHECK(draw.Initialize());

        // A 2x2 texture: red, green / blue, white (point-filtered).
        const std::uint8_t px[] = { 255, 0, 0, 255, 0, 255, 0, 255, 0, 0, 255, 255, 255, 255, 255, 255 };
        const TextureHandle tex = textures.CreateFromPixels("test:2x2", px, 2, 2, TextureFilter::Point);

        CHECK(renderer.BeginFrame());
        renderer.Clear(Colors::Black);
        draw.BeginFrame();
        draw.DrawFilledRect({ 4, 4, 16, 16 }, Colors::Red);
        draw.DrawFilledCircle({ 36, 12 }, 8.0f, Colors::Green);
        draw.DrawFilledRect({ 52, 4, 16, 16 }, Colors::Blue.WithAlpha(0.5f));      // blended over black
        draw.PushClipRect({ 72, 4, 8, 16 });
        draw.DrawFilledRect({ 72, 4, 16, 16 }, Colors::White);                    // half clipped
        draw.PopClipRect();
        draw.DrawImage(*tex, { 96, 4, 16, 16 });
        draw.DrawText("Hello", { 4, 36 }, { nullptr, Colors::White });
        draw.EndFrame();
        CHECK(draw.GetStatistics().Batches >= 2); // shapes/text share the atlas; the image breaks the batch
        renderer.EndFrame();

        std::vector<std::uint32_t> pixels;
        CHECK(renderer.ReadBackBuffer(pixels));
        if (pixels.size() == static_cast<std::size_t>(W) * H)
        {
            CHECK(ColorNear(PixelAt(pixels, W, 12, 12), Colors::Red));
            CHECK(ColorNear(PixelAt(pixels, W, 2, 2), Colors::Black));                // outside the rect
            CHECK(ColorNear(PixelAt(pixels, W, 36, 12), Colors::Green));
            CHECK(ColorNear(PixelAt(pixels, W, 60, 12), { 0.0f, 0.0f, 128 / 255.0f, 1.0f }, 2.0f / 255.0f));
            CHECK(ColorNear(PixelAt(pixels, W, 76, 12), Colors::White));              // inside clip
            CHECK(ColorNear(PixelAt(pixels, W, 84, 12), Colors::Black));              // clipped away
            CHECK(ColorNear(PixelAt(pixels, W, 100, 8), Colors::Red));                // texel (0,0)
            CHECK(ColorNear(PixelAt(pixels, W, 108, 8), Colors::Green));              // texel (1,0)
            CHECK(ColorNear(PixelAt(pixels, W, 100, 16), Colors::Blue));              // texel (0,1)
            int lit = 0;                                                              // the text left marks
            for (std::uint32_t y = 34; y < 60; ++y)
                for (std::uint32_t x = 2; x < 60; ++x)
                    lit += PixelAt(pixels, W, x, y).r > 0.5f ? 1 : 0;
            CHECK(lit > 20);
        }
    }
    if (SUCCEEDED(com))
        CoUninitialize();
}
#endif
