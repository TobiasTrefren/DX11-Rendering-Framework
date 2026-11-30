#include "Logo.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>

namespace
{
    // ---- Embedded logo data (the hero SVG on the nullface.dev home page) -------------
    // The SVG viewBox is "237 205 780 780"; the right half is the left half mirrored by
    // matrix(-1 0 0 1 1254 0).
    constexpr float kViewX = 237.0f, kViewY = 205.0f, kViewSize = 780.0f, kMirror = 1254.0f;
    constexpr float kViewCenterX = kViewX + kViewSize * 0.5f, kViewCenterY = kViewY + kViewSize * 0.5f;

    constexpr const char* kFaceMask =
        "M627.5 212 L627 212 C618 212 610 214 603 218 L376 344 C356 355 341 370 341 392 L341 427 L337 452 "
        "L353 600 C355 610 357 617 362 624 L377 640 L460 712 C464 716 466 719 468 723 L540 903 L612 970 "
        "C617 975 622 977 627 977 L627.5 977 Z";
    constexpr const char* kFaceCut = // black part of the mask (eye socket / cheek)
        "M332 405 L380 500 L527 563 C552 573 571 590 573 605 L580 680 L560 657 L420 600 C408 594 402 587 "
        "399 577 L380 540 L338 453 L328 455 Z";
    constexpr const char* kEye =
        "M438 549 L520 582 C536 588 545 596 546 606 L552 627 L480 600 L463 593 C456 589 453 583 450 577 Z";
    constexpr const char* kBlade =
        "M387 675 L450 727 C454 730 455 733 457 737 L512 880 L428 800 C424 796 422 792 420 787 Z";
    constexpr float kSeamX = 627.0f, kSeamTop = 214.0f, kSeamBottom = 975.0f; // "M627 214 V975"

    constexpr std::uint32_t kBlue = 0x00B4FF, kBracket = 0x2E2E33, kCaption = 0x63636B;

    // Hero layout, in CSS pixels of the site's 440 px box. The SVG fills the box inset by 6%.
    constexpr float kCssBox = 440.0f, kInset = 0.06f;
    constexpr float kCssPerspective = 900.0f, kCssFloat = 6.0f;
    constexpr float kCssBracket = 16.0f;
    constexpr float kCssCaptionInset = 24.0f, kCssCaptionGap = 12.0f, kCssCaptionLine = 16.0f, kCssCaptionSize = 11.0f;
    constexpr float kCaptionSpacing = 0.08f; // letter-spacing, em
    constexpr float kMinCaptionSize = 6.0f;  // DIPs; smaller captions are not drawn
    constexpr float kGroupScale = 1.25f;     // offscreen bitmap size relative to the box (room for the slide-in)

    // Backdrop: a #00B4FF/10% disc (60% of the box) under blur(64px). Its radial falloff,
    // sampled at 8 equal steps out to kGlowRadius (disc radius + 3 sigma, as a fraction of the box).
    constexpr float kGlowRadius = 0.7364f;
    constexpr float kGlowProfile[] = { 0.8808f, 0.8298f, 0.6794f, 0.4597f, 0.2434f, 0.0965f, 0.0278f, 0.0057f, 0.0f };

    // Eye glow: the eye shape under feGaussianBlur(stdDeviation 16), approximated by a fill plus
    // nested round strokes (viewBox units) whose alphas add up to the blurred falloff.
    constexpr float kEyeGlowFill = 0.39f;
    constexpr struct { float width, alpha; } kEyeGlow[] = {
        { 76.0f, 0.0132f }, { 60.0f, 0.0293f }, { 48.0f, 0.0403f }, { 40.0f, 0.0491f },
        { 32.0f, 0.0676f }, { 24.0f, 0.0886f }, { 16.0f, 0.1105f }, { 8.0f, 0.1305f },
    };

    // nf-glitch slices: top/bottom as fractions of the box height (clip-path: inset), and the
    // sideways shift in the site's pixels. Settings::logoGlitchSize sets what the largest (4) becomes.
    constexpr struct { float top, bottom, shift; } kGlitch[] = {
        { 0.18f, 0.36f, -3.0f }, { 0.52f, 0.70f, 4.0f }, { 0.06f, 0.18f, -2.0f }, { 0.70f, 0.88f, 3.0f },
    };
    constexpr float kGlitchMaxShift = 4.0f;
    constexpr double kGlitchBurst = 0.392; // seconds a burst lasts: three slices of 0.112 s and one of 0.056 s

    // ---- Timeline (seconds since the logo appeared) -------------------------------------

    // CSS cubic-bezier(x1, y1, x2, y2) evaluated at progress u in [0, 1].
    float CubicBezier(float x1, float y1, float x2, float y2, float u)
    {
        u = std::clamp(u, 0.0f, 1.0f);
        auto bez = [](float a, float b, float t) { const float s = 1.0f - t; return 3 * s * s * t * a + 3 * s * t * t * b + t * t * t; };
        float lo = 0.0f, hi = 1.0f, t = u;
        for (int i = 0; i < 24; ++i) // bisection on x(t) = u: monotonic for valid CSS curves
        {
            t = 0.5f * (lo + hi);
            (bez(x1, x2, t) < u ? lo : hi) = t;
        }
        return bez(y1, y2, t);
    }
    float EaseOutExpo(float u) { return CubicBezier(0.16f, 1.0f, 0.3f, 1.0f, u); } // the site's intro curve
    float EaseOut(float u) { return CubicBezier(0.0f, 0.0f, 0.58f, 1.0f, u); }
    float EaseInOut(float u) { return CubicBezier(0.42f, 0.0f, 0.58f, 1.0f, u); }

    // Linear progress (0..1) of a tween that starts at `delay` and lasts `duration`.
    float Tween(double t, double delay, double duration)
    {
        return static_cast<float>(std::clamp((t - delay) / duration, 0.0, 1.0));
    }

    // Eyes: opacity runs through the keys 0, 1, 0.15, 1, 0.4, 1 over 0.7 s from 1.4 s. The
    // ease-out spans the whole run, so the first flickers are quick and the last one lingers.
    float EyeFlicker(double t)
    {
        static constexpr float keys[] = { 0.0f, 1.0f, 0.15f, 1.0f, 0.4f, 1.0f };
        const float u = EaseOut(Tween(t, 1.4, 0.7)) * 5.0f;
        const int i = std::min(static_cast<int>(u), 4);
        return keys[i] + (keys[i + 1] - keys[i]) * (u - static_cast<float>(i));
    }

    // nf-breathe: the eye glow fades 1 -> 0.45 and back, 2.6 s each way, from 3 s.
    float Breathe(double t)
    {
        if (t < 3.0)
            return 1.0f;
        const double cycles = (t - 3.0) / 2.6;
        const float u = static_cast<float>(cycles - std::floor(cycles));
        const bool back = static_cast<long long>(cycles) % 2 == 1;
        return 1.0f - 0.55f * EaseInOut(back ? 1.0f - u : u);
    }

    // Float: y goes 0 -> -1 -> 0 (times kCssFloat) every 6 s.
    float Float(double t)
    {
        const double cycles = t / 6.0;
        const float u = static_cast<float>(cycles - std::floor(cycles)) * 2.0f;
        return u < 1.0f ? -EaseInOut(u) : EaseInOut(u - 1.0f) - 1.0f;
    }

    // Sheen and scan line share one linear sweep: 2.4 s long, every 4.8 s, first at 2.6 s.
    // Returns 0..1 during a sweep and 1 while resting (before the first one and in between).
    float Sweep(double t)
    {
        return t < 2.6 ? 1.0f : static_cast<float>(std::min(std::fmod(t - 2.6, 4.8) / 2.4, 1.0));
    }

    // nf-glitch (step-end): once per `interval` (5.6 s on the site) the four slices flash one after
    // another. The first layer starts its cycle at 3.6 s and bursts at the end of it; the second
    // plays the cycle backwards from 3.65 s, so it bursts first and then again right after every
    // burst of the first. Returns a kGlitch index, or -1 between bursts.
    int GlitchSlice(double t, bool second, double interval)
    {
        const double start = second ? 3.65 : 3.6;
        if (t < start)
            return -1;
        const double phase = std::fmod(t - start, interval);
        if (second)
            return phase >= kGlitchBurst ? -1 : phase >= 0.28 ? 0 : phase >= 0.168 ? 1 : phase >= 0.056 ? 2 : 3;
        const double into = phase - (interval - kGlitchBurst);
        return into < 0.0 ? -1 : into < 0.112 ? 0 : into < 0.224 ? 1 : into < 0.336 ? 2 : 3;
    }

    // nf-jolt (during the first layer's burst): the whole mask jumps sideways, by `shift` of the
    // site's pixels, and leans by `skew` degrees.
    void Jolt(double t, double interval, float& shift, float& skew)
    {
        shift = skew = 0.0f;
        if (t < 3.6)
            return;
        const double into = std::fmod(t - 3.6, interval) - (interval - kGlitchBurst);
        if (into >= 0.28) { shift = 1.0f; skew = 2.0f; }
        else if (into >= 0.224) { /* back at rest for one step */ }
        else if (into >= 0.112) { shift = -3.0f; }
        else if (into >= 0.0) { shift = 2.0f; skew = -3.0f; }
    }

    // The site's 3D tilt as one perspective matrix for DrawBitmap (row vectors, x' = X / W):
    // CSS perspective(depth) on the box, and translateY(bob) rotateX(tiltX) rotateY(tiltY) on
    // the mask, both about the point (cx, cy). Angles are in degrees.
    D2D1_MATRIX_4X4_F TiltMatrix(float cx, float cy, float tiltX, float tiltY, float bob, float depth)
    {
        constexpr float rad = 3.14159265f / 180.0f;
        const float sx = std::sin(tiltX * rad), cosx = std::cos(tiltX * rad);
        const float sy = std::sin(tiltY * rad), cosy = std::cos(tiltY * rad);
        // Where the bitmap's x and y axes end up (X, Y, Z), and how much they add to W = 1 - Z / depth.
        const float ax[4] = { cosy, sx * sy, -cosx * sy, cosx * sy / depth };
        const float ay[4] = { 0.0f, cosx, sx, -sx / depth };
        D2D1_MATRIX_4X4_F m{};
        m._11 = ax[0] + cx * ax[3]; m._12 = ax[1] + cy * ax[3]; m._13 = ax[2]; m._14 = ax[3];
        m._21 = ay[0] + cx * ay[3]; m._22 = ay[1] + cy * ay[3]; m._23 = ay[2]; m._24 = ay[3];
        m._33 = 1.0f;
        m._41 = cx - cx * m._11 - cy * m._21;
        m._42 = cy + bob - cx * m._12 - cy * m._22;
        m._43 = -cx * m._13 - cy * m._23;
        m._44 = 1.0f - cx * m._14 - cy * m._24;
        return m;
    }

    // ---- Direct2D helpers ---------------------------------------------------------------

    // Parses an absolute SVG path using M, L, C and Z (all the logo needs).
    ComPtr<ID2D1PathGeometry> ParsePath(ID2D1Factory1* factory, const char* d)
    {
        ComPtr<ID2D1PathGeometry> path;
        ComPtr<ID2D1GeometrySink> sink;
        if (FAILED(factory->CreatePathGeometry(&path)) || FAILED(path->Open(&sink)))
            return nullptr;
        sink->SetFillMode(D2D1_FILL_MODE_WINDING);

        auto number = [&d]() {
            while (*d == ' ' || *d == ',') ++d;
            char* end = nullptr;
            const float v = std::strtof(d, &end);
            d = end;
            return v;
        };
        bool open = false;
        while (*d)
        {
            while (*d == ' ') ++d;
            const char cmd = *d ? *d++ : '\0';
            if (cmd == 'M')
            {
                if (open) sink->EndFigure(D2D1_FIGURE_END_OPEN);
                const float x = number(), y = number();
                sink->BeginFigure({ x, y }, D2D1_FIGURE_BEGIN_FILLED);
                open = true;
            }
            else if (cmd == 'L')
            {
                const float x = number(), y = number();
                sink->AddLine({ x, y });
            }
            else if (cmd == 'C')
            {
                // Declarators are evaluated in order, so the six numbers are read left to right.
                const float x1 = number(), y1 = number(), x2 = number(), y2 = number(), x3 = number(), y3 = number();
                sink->AddBezier({ { x1, y1 }, { x2, y2 }, { x3, y3 } });
            }
            else if (cmd == 'Z')
            {
                sink->EndFigure(D2D1_FIGURE_END_CLOSED);
                open = false;
            }
        }
        if (open) sink->EndFigure(D2D1_FIGURE_END_OPEN);
        return SUCCEEDED(sink->Close()) ? path : nullptr;
    }

    // a (+) b, with b optionally transformed first.
    ComPtr<ID2D1PathGeometry> Combine(ID2D1Factory1* factory, ID2D1Geometry* a, ID2D1Geometry* b, D2D1_COMBINE_MODE mode,
                                      const D2D1_MATRIX_3X2_F* transformB = nullptr)
    {
        ComPtr<ID2D1PathGeometry> path;
        ComPtr<ID2D1GeometrySink> sink;
        if (!a || !b || FAILED(factory->CreatePathGeometry(&path)) || FAILED(path->Open(&sink)) ||
            FAILED(a->CombineWithGeometry(b, mode, transformB, sink.Get())) || FAILED(sink->Close()))
            return nullptr;
        return path;
    }

    ComPtr<ID2D1LinearGradientBrush> MakeGradient(ID2D1DeviceContext* ctx, D2D1_POINT_2F a, D2D1_POINT_2F b,
                                                  std::initializer_list<D2D1_GRADIENT_STOP> stops)
    {
        ComPtr<ID2D1GradientStopCollection> collection;
        ComPtr<ID2D1LinearGradientBrush> brush;
        if (SUCCEEDED(ctx->CreateGradientStopCollection(stops.begin(), static_cast<UINT32>(stops.size()), &collection)))
            ctx->CreateLinearGradientBrush({ a, b }, collection.Get(), &brush);
        return brush;
    }

    D2D1_COLOR_F Hex(std::uint32_t rgb, float a = 1.0f)
    {
        return { ((rgb >> 16) & 0xFF) / 255.0f, ((rgb >> 8) & 0xFF) / 255.0f, (rgb & 0xFF) / 255.0f, a };
    }

    // A caption that decodes left to right: one more character settles every 28 ms, the rest are
    // re-rolled every 30 ms. Drawn per character to get the site's letter-spacing.
    void DrawCaption(Draw& draw, std::wstring_view text, float x, float y, float advance, double elapsed,
                     const Color& color, const TextStyle& style)
    {
        static constexpr wchar_t alphabet[] = L"ABCDEFGHJKLMNPQRSTUVWXYZ0123456789/<>_";
        if (elapsed < 0.0)
            return;
        const auto tick = static_cast<std::uint32_t>(std::min(elapsed, 3600.0) / 0.03);
        const auto settled = static_cast<size_t>(tick * 0.03 / 0.028);
        for (size_t i = 0; i < text.size(); ++i)
        {
            wchar_t c = text[i];
            if (i >= settled && c != L' ')
            {
                const std::uint32_t hash = (tick * 131u + static_cast<std::uint32_t>(i)) * 2654435761u;
                c = alphabet[(hash >> 16) % 38u];
            }
            draw.Text(std::wstring_view(&c, 1), x + static_cast<float>(i) * advance, y, color, style);
        }
    }
}

bool Logo::Init(Draw& draw)
{
    m_hwnd = draw.Window();
    ID2D1Factory1* factory = draw.Factory();
    const ComPtr<ID2D1PathGeometry> mask = ParsePath(factory, kFaceMask);
    const ComPtr<ID2D1PathGeometry> cut = ParsePath(factory, kFaceCut);
    m_eye = ParsePath(factory, kEye);
    m_blade = ParsePath(factory, kBlade);

    // SVG mask (white shape, black cut-out) == geometry difference.
    m_face = Combine(factory, mask.Get(), cut.Get(), D2D1_COMBINE_MODE_EXCLUDE);
    // Face + blade, then the same again mirrored: everything that is "metal".
    const ComPtr<ID2D1PathGeometry> half = Combine(factory, m_face.Get(), m_blade.Get(), D2D1_COMBINE_MODE_UNION);
    const D2D1_MATRIX_3X2_F mirror = D2D1::Matrix3x2F(-1, 0, 0, 1, kMirror, 0);
    m_metal = Combine(factory, half.Get(), half.Get(), D2D1_COMBINE_MODE_UNION, &mirror);
    if (!m_face || !m_eye || !m_blade || !m_metal)
        return false;

    const D2D1_STROKE_STYLE_PROPERTIES round = D2D1::StrokeStyleProperties(
        D2D1_CAP_STYLE_ROUND, D2D1_CAP_STYLE_ROUND, D2D1_CAP_STYLE_ROUND, D2D1_LINE_JOIN_ROUND);
    return SUCCEEDED(factory->CreateStrokeStyle(round, nullptr, 0, &m_roundStroke));
}

bool Logo::CreateDeviceResources(Draw& draw)
{
    ID2D1DeviceContext* ctx = draw.Context();
    m_leftBrush  = MakeGradient(ctx, { 340, 210 }, { 627, 980 }, { { 0, Hex(0xFFFFFF) }, { 1, Hex(0xECEDF2) } });
    m_rightBrush = MakeGradient(ctx, { 340, 210 }, { 627, 980 }, { { 0, Hex(0xE6E7EC) }, { 1, Hex(0xD3D4DB) } });
    m_bladeBrush = MakeGradient(ctx, { 387, 675 }, { 512, 880 }, { { 0, Hex(0xE4E5EA) }, { 1, Hex(0xC8C9D1) } });
    m_eyeBrush   = MakeGradient(ctx, { 438, 549 }, { 552, 627 }, { { 0, Hex(0x3CCBFF) }, { 1, Hex(0x00A6F0) } });
    // Sheen: transparent -> 90% white -> transparent across the band, at 60% (end points are set per frame).
    m_sheenBrush = MakeGradient(ctx, { 0, 0 }, { 1, 0 }, { { 0, Hex(0xFFFFFF, 0) }, { 0.5f, Hex(0xFFFFFF, 0.9f) }, { 1, Hex(0xFFFFFF, 0) } });
    // Scan line: transparent -> blue -> transparent across the full width.
    m_scanBrush  = MakeGradient(ctx, { kViewX, 0 }, { kViewX + kViewSize, 0 }, { { 0, Hex(kBlue, 0) }, { 0.5f, Hex(kBlue) }, { 1, Hex(kBlue, 0) } });

    // Backdrop glow (centre and radius are set per frame).
    D2D1_GRADIENT_STOP stops[std::size(kGlowProfile)];
    for (size_t i = 0; i < std::size(stops); ++i)
        stops[i] = { static_cast<float>(i) / static_cast<float>(std::size(stops) - 1), Hex(kBlue, 0.1f * kGlowProfile[i]) };
    ComPtr<ID2D1GradientStopCollection> collection;
    m_glowBrush.Reset();
    if (SUCCEEDED(ctx->CreateGradientStopCollection(stops, static_cast<UINT32>(std::size(stops)), &collection)))
        ctx->CreateRadialGradientBrush(D2D1::RadialGradientBrushProperties({ 0, 0 }, { 0, 0 }, 1, 1), collection.Get(), &m_glowBrush);

    m_solid.Reset();
    ctx->CreateSolidColorBrush(Hex(kBlue), &m_solid);
    m_group.Reset(); // belongs to the old device; Render() recreates it
    m_generation = draw.DeviceGeneration();
    if (!m_leftBrush || !m_rightBrush || !m_bladeBrush || !m_eyeBrush || !m_sheenBrush || !m_scanBrush || !m_glowBrush || !m_solid)
        return false;
    m_sheenBrush->SetOpacity(0.6f);
    return true;
}

void Logo::Update(float dt, const Settings& s)
{
    if (!s.logoEnabled)
        return;
    dt *= std::max(s.logoSpeed, 0.0f);
    m_time += dt;

    // Cursor position in the window, -1..1. Like the page, it only updates while the cursor is inside.
    POINT cursor{};
    RECT client{};
    if (m_hwnd && GetCursorPos(&cursor) && ScreenToClient(m_hwnd, &cursor) && GetClientRect(m_hwnd, &client) &&
        PtInRect(&client, cursor))
    {
        m_pointerX = 2.0f * static_cast<float>(cursor.x) / static_cast<float>(client.right) - 1.0f;
        m_pointerY = 2.0f * static_cast<float>(cursor.y) / static_cast<float>(client.bottom) - 1.0f;
    }

    // The tilt follows the cursor through a spring (stiffness 90, damping 18): rotateX up to 9
    // degrees, rotateY up to 12. With logoTilt off it settles back to flat and stays there.
    const float targetX = s.logoTilt ? -9.0f * m_pointerY : 0.0f, targetY = s.logoTilt ? 12.0f * m_pointerX : 0.0f;
    constexpr float step = 1.0f / 240.0f;
    for (float left = dt; left > 0.0f; left -= step)
    {
        const float h = std::min(left, step);
        m_tiltSpeedX += (90.0f * (targetX - m_tiltX) - 18.0f * m_tiltSpeedX) * h;
        m_tiltSpeedY += (90.0f * (targetY - m_tiltY) - 18.0f * m_tiltSpeedY) * h;
        m_tiltX += m_tiltSpeedX * h;
        m_tiltY += m_tiltSpeedY * h;
    }
}

// Draws the mask (everything that tilts) in viewBox coordinates; `view` maps them to the target.
// `glitchUnit` is how many viewBox units one of the site's pixels of glitch travel is.
void Logo::DrawMask(ID2D1DeviceContext* ctx, const D2D1::Matrix3x2F& view, const Settings& s, float glitchUnit)
{
    const double t = m_time;
    const bool ambient = s.logoLoop;
    const D2D1::Matrix3x2F mirror(-1, 0, 0, 1, kMirror, 0);

    // One glitch slice: a horizontal strip of the silhouette in a flat colour, pushed sideways.
    // `tint` is the faint colour it leaves on the metal itself.
    const double interval = std::max(static_cast<double>(s.logoGlitchInterval), 0.5);
    const float strength = std::clamp(s.logoGlitchOpacity, 0.0f, 1.0f);
    auto glitch = [&](bool second, bool tint) {
        const int slice = s.logoGlitch ? GlitchSlice(t, second, interval) : -1;
        if (slice < 0)
            return;
        const auto& g = kGlitch[slice];
        const Color& color = second ? s.logoGlitchColorB : s.logoGlitchColorA;
        ctx->SetTransform(view);
        ctx->PushAxisAlignedClip({ kViewX - kViewSize, kViewY + kViewSize * g.top, kViewX + 2 * kViewSize, kViewY + kViewSize * g.bottom },
                                 D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
        m_solid->SetColor({ color.r, color.g, color.b, 1.0f });
        if (tint)
        {
            // The site blends the slice with "screen", which only lifts the near-white metal
            // slightly towards the colour: an additive pass at a tenth of the strength.
            ctx->SetPrimitiveBlend(D2D1_PRIMITIVE_BLEND_ADD);
            m_solid->SetOpacity(0.1f * strength * color.a);
            ctx->FillGeometry(m_metal.Get(), m_solid.Get());
            ctx->SetPrimitiveBlend(D2D1_PRIMITIVE_BLEND_SOURCE_OVER);
        }
        else
        {
            // Drawn under the mask, so it shows as a coloured fringe wherever it sticks out.
            ctx->SetTransform(D2D1::Matrix3x2F::Translation(g.shift * glitchUnit, 0) * view);
            m_solid->SetOpacity(strength * color.a);
            ctx->FillGeometry(m_metal.Get(), m_solid.Get());
        }
        ctx->PopAxisAlignedClip();
    };
    glitch(false, false);
    glitch(true, false);

    // ---- The two halves: face, eye glow, eye, blade (the right one is the left one mirrored) ----
    const float face = EaseOutExpo(Tween(t, 0.25, 0.7));   // slides in from 180 units out
    const float blade = EaseOutExpo(Tween(t, 0.85, 0.7));  // slides in from (-70, 90)
    const float eyes = EyeFlicker(t);
    const float glow = eyes * (ambient ? Breathe(t) : 1.0f);
    const D2D1::Matrix3x2F faceSlide = D2D1::Matrix3x2F::Translation(-180.0f * (1.0f - face), 0);
    const D2D1::Matrix3x2F bladeSlide = D2D1::Matrix3x2F::Translation(-70.0f * (1.0f - blade), 90.0f * (1.0f - blade));
    for (const bool right : { false, true })
    {
        const D2D1::Matrix3x2F half = right ? mirror * view : view;
        if (face > 0.0f)
        {
            ID2D1LinearGradientBrush* brush = right ? m_rightBrush.Get() : m_leftBrush.Get();
            brush->SetOpacity(face);
            ctx->SetTransform(faceSlide * half);
            ctx->FillGeometry(m_face.Get(), brush);
        }
        if (eyes > 0.0f)
        {
            ctx->SetTransform(half);
            m_solid->SetColor(Hex(kBlue));
            m_solid->SetOpacity(kEyeGlowFill * glow);
            ctx->FillGeometry(m_eye.Get(), m_solid.Get());
            for (const auto& layer : kEyeGlow)
            {
                m_solid->SetOpacity(layer.alpha * glow);
                ctx->DrawGeometry(m_eye.Get(), m_solid.Get(), layer.width, m_roundStroke.Get());
            }
            m_eyeBrush->SetOpacity(eyes);
            ctx->FillGeometry(m_eye.Get(), m_eyeBrush.Get());
        }
        if (blade > 0.0f)
        {
            m_bladeBrush->SetOpacity(blade);
            ctx->SetTransform(bladeSlide * half);
            ctx->FillGeometry(m_blade.Get(), m_bladeBrush.Get());
        }
    }
    ctx->SetTransform(view);

    // ---- Centre seam: a thin white line drawn top to bottom ----
    const float seam = EaseOutExpo(Tween(t, 0.75, 0.8));
    if (seam > 0.0f)
    {
        m_solid->SetColor(Hex(0xFFFFFF));
        m_solid->SetOpacity(0.5f);
        ctx->DrawLine({ kSeamX, kSeamTop }, { kSeamX, kSeamTop + (kSeamBottom - kSeamTop) * seam }, m_solid.Get(), 1.5f);
    }

    const float sweep = Sweep(t);
    if (ambient && sweep < 1.0f)
    {
        // ---- Sheen: a white band 200 units wide, leaning 18 degrees, crossing the metal ----
        // Filling the silhouette with a gradient that runs across the band draws exactly the
        // part of the band that lies on the metal (the gradient is transparent outside it).
        constexpr float cos18 = 0.951057f, sin18 = 0.309017f;
        const float bandX = 250.0f + 950.0f * sweep, bandY = 600.0f; // band centre
        m_sheenBrush->SetStartPoint({ bandX - 100.0f * cos18, bandY - 100.0f * sin18 });
        m_sheenBrush->SetEndPoint({ bandX + 100.0f * cos18, bandY + 100.0f * sin18 });
        ctx->FillGeometry(m_metal.Get(), m_sheenBrush.Get());

        // ---- Scan line: travels top to bottom, fading in and out over the first and last third ----
        const float y = kViewY + kViewSize * sweep;
        m_scanBrush->SetOpacity(std::min(1.0f, 3.0f * std::min(sweep, 1.0f - sweep)));
        ctx->FillRectangle({ kViewX, y, kViewX + kViewSize, y + 4.0f }, m_scanBrush.Get());
    }

    glitch(false, true);
    glitch(true, true);
    m_solid->SetOpacity(1.0f);
}

void Logo::Render(Draw& draw, const Settings& s)
{
    const float size = std::min(s.logoWidth, s.logoHeight);
    const float opacity = std::min(s.logoOpacity, 1.0f);
    if (!s.logoEnabled || opacity <= 0.0f || size <= 0.0f || !m_metal || !m_roundStroke)
        return;
    if (m_generation != draw.DeviceGeneration() && !CreateDeviceResources(draw))
        return;
    ID2D1DeviceContext* ctx = draw.Context();
    const double t = m_time;

    // ---- Placement: a square box (DIPs); `px` is one CSS pixel of the site's layout ----
    const float x = (s.logoCentered ? (draw.Width() - s.logoWidth) * 0.5f : s.logoX) + (s.logoWidth - size) * 0.5f;
    const float y = (s.logoCentered ? (draw.Height() - s.logoHeight) * 0.5f : s.logoY) + (s.logoHeight - size) * 0.5f;
    const float cx = x + size * 0.5f, cy = y + size * 0.5f;
    const float px = size / kCssBox;

    // ---- Backdrop glow, fading in ----
    const float backdrop = EaseOut(Tween(t, 1.3, 0.4));
    if (backdrop > 0.0f)
    {
        const float radius = kGlowRadius * size;
        m_glowBrush->SetCenter({ cx, cy });
        m_glowBrush->SetRadiusX(radius);
        m_glowBrush->SetRadiusY(radius);
        m_glowBrush->SetOpacity(backdrop * opacity);
        ctx->FillEllipse({ { cx, cy }, radius, radius }, m_glowBrush.Get());
    }

    // ---- Corner brackets: fade in while shrinking from 1.6x, one after another ----
    m_solid->SetColor(Hex(kBracket));
    for (int i = 0; i < 4; ++i)
    {
        const float p = EaseOut(Tween(t, 0.1 + 0.07 * i, 0.5));
        if (p <= 0.0f)
            continue;
        const bool right = (i & 1) != 0, bottom = (i & 2) != 0;
        const float len = kCssBracket * px, line = std::max(px, 1.0f);
        const float bx = right ? x + size - len : x, by = bottom ? y + size - len : y;
        const float barY = bottom ? by + len - line : by; // the horizontal bar
        const float barX = right ? bx + len - line : bx;  // the vertical bar (beside the horizontal one)
        const float scale = 1.6f - 0.6f * p;
        ctx->SetTransform(D2D1::Matrix3x2F::Scale(scale, scale, { bx + len * 0.5f, by + len * 0.5f }));
        m_solid->SetOpacity(p * opacity);
        ctx->FillRectangle({ bx, barY, bx + len, barY + line }, m_solid.Get());
        ctx->FillRectangle({ barX, bottom ? by : by + line, barX + line, bottom ? by + len - line : by + len }, m_solid.Get());
    }
    m_solid->SetOpacity(1.0f);
    ctx->SetTransform(D2D1::Matrix3x2F::Identity());

    // ---- The mask ----
    // It is drawn into an offscreen bitmap first: that gives it one opacity as a whole, keeps the
    // glitch blending to itself, and is the only thing Direct2D can tilt in 3D.
    float dpi = 96.0f, dpiY = 96.0f;
    ctx->GetDpi(&dpi, &dpiY);
    const float wanted = std::ceil(kGroupScale * size * dpi / 96.0f); // pixels, one per screen pixel
    const UINT32 pixels = static_cast<UINT32>(std::clamp(wanted, 1.0f, static_cast<float>(ctx->GetMaximumBitmapSize())));
    if (!m_group || m_group->GetPixelSize().width != pixels)
    {
        const D2D1_BITMAP_PROPERTIES1 props = D2D1::BitmapProperties1(
            D2D1_BITMAP_OPTIONS_TARGET, D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED), dpi, dpi);
        m_group.Reset();
        if (FAILED(ctx->CreateBitmap(D2D1::SizeU(pixels, pixels), nullptr, 0, &props, &m_group)))
            return;
    }
    const float groupSize = static_cast<float>(pixels) * 96.0f / dpi; // the bitmap's own size in DIPs
    const float shrink = static_cast<float>(pixels) / wanted;         // 1, unless the logo outgrows the largest bitmap
    const float unit = (1.0f - 2.0f * kInset) * size / kViewSize;     // DIPs on screen per viewBox unit

    // The glitch: logoGlitchSize is how far the widest slice travels on screen, in DIPs.
    const float glitchScale = s.logoGlitch ? std::max(s.logoGlitchSize, 0.0f) / kGlitchMaxShift : 0.0f;
    float joltShift = 0.0f, joltSkew = 0.0f;
    if (s.logoGlitch)
        Jolt(t, std::max(static_cast<double>(s.logoGlitchInterval), 0.5), joltShift, joltSkew);
    const float skew = std::tan(std::clamp(joltSkew * glitchScale, -45.0f, 45.0f) * 3.14159265f / 180.0f);

    // viewBox units -> bitmap DIPs, with the jolt (a sideways shift and skew about the centre).
    const D2D1::Matrix3x2F view =
        D2D1::Matrix3x2F(1, 0, skew, 1, joltShift * glitchScale / unit - kViewCenterY * skew, 0) *
        D2D1::Matrix3x2F::Translation(-kViewCenterX, -kViewCenterY) * D2D1::Matrix3x2F::Scale(unit * shrink, unit * shrink) *
        D2D1::Matrix3x2F::Translation(groupSize * 0.5f, groupSize * 0.5f);

    ComPtr<ID2D1Image> screen;
    ctx->GetTarget(&screen);
    ctx->SetTarget(m_group.Get());
    ctx->Clear(Hex(0, 0.0f));
    DrawMask(ctx, view, s, glitchScale / unit);
    ctx->SetTarget(screen.Get());

    // Onto the screen, centred on the box. The bitmap's corner sits at the origin of its own
    // space and a plain translation puts it in place, so the tilt matrix only has to pivot about
    // the bitmap's centre. Without a tilt it is a straight copy, kept on whole pixels sideways.
    const float extent = groupSize / shrink; // DIPs it covers on screen
    const float groupX = std::round((cx - extent * 0.5f) * dpi / 96.0f) * 96.0f / dpi, groupY = cy - extent * 0.5f;
    const float bob = s.logoLoop ? kCssFloat * px * Float(t) : 0.0f;
    const D2D1_RECT_F dest = { 0.0f, 0.0f, extent, extent };
    if (std::abs(m_tiltX) > 0.01f || std::abs(m_tiltY) > 0.01f)
    {
        const D2D1_MATRIX_4X4_F tilt = TiltMatrix(extent * 0.5f, extent * 0.5f, m_tiltX, m_tiltY, bob, kCssPerspective * px);
        ctx->SetTransform(D2D1::Matrix3x2F::Translation(groupX, groupY));
        ctx->DrawBitmap(m_group.Get(), &dest, opacity, D2D1_INTERPOLATION_MODE_LINEAR, nullptr, &tilt);
    }
    else
    {
        ctx->SetTransform(D2D1::Matrix3x2F::Translation(groupX, groupY + bob));
        ctx->DrawBitmap(m_group.Get(), &dest, opacity, D2D1_INTERPOLATION_MODE_LINEAR, nullptr, nullptr);
    }
    ctx->SetTransform(D2D1::Matrix3x2F::Identity());

    // ---- Captions under the box (the site uses Geist Mono 11 px, uppercase, in grey) ----
    const TextStyle style{ .family = L"Consolas", .size = kCssCaptionSize * px, .weight = 500 };
    if (style.size >= kMinCaptionSize)
    {
        constexpr std::wstring_view name = L"NULLFACE", id = L"ID 0X0000 / NULL";
        const D2D1_SIZE_F cell = draw.MeasureText(L"0", style);
        const float advance = cell.width + kCaptionSpacing * style.size;
        const float top = y + size + kCssCaptionGap * px + (kCssCaptionLine * px - cell.height) * 0.5f;
        const float inset = kCssCaptionInset * px;
        const Color color = Color::Hex(kCaption, opacity);
        DrawCaption(draw, name, x + inset, top, advance, t - 1.4, color, style);
        DrawCaption(draw, id, x + size - inset - advance * static_cast<float>(id.size()), top, advance, t - 1.7, color, style);
    }
}
