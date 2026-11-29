#include "Logo.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>

namespace
{
    // ---- Embedded logo data (from the nullface.dev splash SVG) -----------------------
    // The SVG viewBox is "237 205 780 780"; the right half is the left half mirrored by
    // matrix(-1 0 0 1 1254 0).
    constexpr float kViewX = 237.0f, kViewY = 205.0f, kViewSize = 780.0f, kMirror = 1254.0f;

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

    // Splash layout, in CSS pixels of the original 112 px logo.
    constexpr float kCssLogo = 112.0f;
    constexpr float kCssScanOverhang = 16.0f, kCssScanHeight = 2.0f, kCssScanGlow = 12.0f;
    constexpr float kCssBarGap = 28.0f, kCssBarWidth = 120.0f, kCssBarHeight = 2.0f;

    // Timeline (seconds at speed 1).
    constexpr float kRevealTime = 0.6f;
    constexpr float kEyeStart = 0.45f, kEyeTime = 0.5f;
    constexpr float kBarTime = 1.0f, kBarFade = 0.25f;
    constexpr float kHoldUntil = 4.0f, kExitTime = 0.45f, kLoopLength = 5.0f;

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
    float EaseOutExpo(float u) { return CubicBezier(0.16f, 1.0f, 0.3f, 1.0f, u); }   // sp-in / sp-scan
    float EaseInOut(float u) { return CubicBezier(0.65f, 0.0f, 0.35f, 1.0f, u); }    // sp-bar / exit

    // sp-eyes keyframes with step-end timing: 0% 1, 20% .15, 40% 1, 60% .4, 80% 1.
    float EyeOpacity(float t)
    {
        if (t < kEyeStart) return 0.0f;
        const float u = (t - kEyeStart) / kEyeTime;
        if (u >= 0.8f) return 1.0f;
        if (u >= 0.6f) return 0.4f;
        if (u >= 0.4f) return 1.0f;
        if (u >= 0.2f) return 0.15f;
        return 1.0f;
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
}

bool Logo::Init(Draw& draw)
{
    ID2D1Factory1* factory = draw.Factory();
    const ComPtr<ID2D1PathGeometry> mask = ParsePath(factory, kFaceMask);
    const ComPtr<ID2D1PathGeometry> cut = ParsePath(factory, kFaceCut);
    m_eye = ParsePath(factory, kEye);
    m_blade = ParsePath(factory, kBlade);
    if (!mask || !cut || !m_eye || !m_blade)
        return false;

    // SVG mask (white shape, black cut-out) == geometry difference.
    ComPtr<ID2D1GeometrySink> sink;
    if (FAILED(factory->CreatePathGeometry(&m_face)) || FAILED(m_face->Open(&sink)) ||
        FAILED(mask->CombineWithGeometry(cut.Get(), D2D1_COMBINE_MODE_EXCLUDE, nullptr, sink.Get())) ||
        FAILED(sink->Close()))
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
    // Scan line: linear-gradient(90deg, transparent, #00b4ff, transparent) across its width (set per frame).
    m_scanBrush  = MakeGradient(ctx, { 0, 0 }, { 1, 0 }, { { 0, Hex(0x00B4FF, 0) }, { 0.5f, Hex(0x00B4FF) }, { 1, Hex(0x00B4FF, 0) } });
    m_solid.Reset();
    ctx->CreateSolidColorBrush(Hex(0x00B4FF), &m_solid);
    m_generation = draw.DeviceGeneration();
    return m_leftBrush && m_rightBrush && m_bladeBrush && m_eyeBrush && m_scanBrush && m_solid;
}

void Logo::Update(float dt, const Settings& s)
{
    if (!s.logoEnabled)
        return;
    m_time += dt * std::max(s.logoSpeed, 0.0f);
    if (s.logoLoop && m_time >= kLoopLength)
        m_time = std::fmod(m_time, kLoopLength);
}

void Logo::Render(Draw& draw, const Settings& s)
{
    if (!s.logoEnabled || s.logoOpacity <= 0.0f || s.logoWidth <= 0.0f || s.logoHeight <= 0.0f || !m_face)
        return;
    if (m_generation != draw.DeviceGeneration() && !CreateDeviceResources(draw))
        return;
    ID2D1DeviceContext* ctx = draw.Context();
    const float t = m_time;

    // ---- Phase values -----------------------------------------------------------
    const float reveal = EaseOutExpo(t / kRevealTime);
    float scale = 0.94f + 0.06f * reveal;
    float opacity = s.logoOpacity;
    if (s.logoLoop && t >= kHoldUntil) // exit: scale to 1.15 and fade (".is-done")
    {
        const float e = EaseInOut((t - kHoldUntil) / kExitTime);
        scale = 1.0f + 0.15f * e;
        opacity *= 1.0f - std::clamp((t - kHoldUntil) / 0.35f, 0.0f, 1.0f);
    }
    if (opacity <= 0.0f)
        return;

    // ---- Placement: logo units (viewBox) -> DIPs ----------------------------------------
    const float w = s.logoWidth, h = s.logoHeight;
    const float x = s.logoCentered ? (draw.Width() - w) * 0.5f : s.logoX;
    const float y = s.logoCentered ? (draw.Height() - h) * 0.5f : s.logoY;
    const float cx = kViewX + kViewSize * 0.5f, cy = kViewY + kViewSize * 0.5f;
    const D2D1::Matrix3x2F base =
        D2D1::Matrix3x2F::Translation(-cx, -cy) * D2D1::Matrix3x2F::Scale(scale, scale) *
        D2D1::Matrix3x2F::Translation(cx - kViewX, cy - kViewY) *
        D2D1::Matrix3x2F::Scale(w / kViewSize, h / kViewSize) * D2D1::Matrix3x2F::Translation(x, y);
    const D2D1::Matrix3x2F mirror = D2D1::Matrix3x2F(-1, 0, 0, 1, kMirror, 0) * base;
    const float unitsPerCss = kViewSize / kCssLogo;

    // Group opacity, so overlapping parts don't show through each other.
    ctx->PushLayer(D2D1::LayerParameters1(D2D1::InfiniteRect(), nullptr, D2D1_ANTIALIAS_MODE_PER_PRIMITIVE,
                                          D2D1::IdentityMatrix(), opacity, nullptr, D2D1_LAYER_OPTIONS1_NONE),
                   nullptr);

    // ---- Logo body, revealed top-to-bottom (clip-path: inset(0 0 X%)) ---------------
    ctx->SetTransform(base);
    ctx->PushAxisAlignedClip({ kViewX - 200, kViewY - 200, kViewX + kViewSize + 200, kViewY + kViewSize * reveal },
                             D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
    ctx->FillGeometry(m_face.Get(), m_leftBrush.Get());
    ctx->FillGeometry(m_blade.Get(), m_bladeBrush.Get());
    ctx->SetTransform(mirror);
    ctx->FillGeometry(m_face.Get(), m_rightBrush.Get());
    ctx->FillGeometry(m_blade.Get(), m_bladeBrush.Get());

    // Eyes: blue glow (soft layered strokes approximate the SVG blur) + gradient fill.
    const float eyes = EyeOpacity(t);
    if (eyes > 0.0f)
    {
        static constexpr float glowWidths[] = { 64.0f, 44.0f, 28.0f, 14.0f };
        static constexpr float glowAlpha[] = { 0.05f, 0.08f, 0.12f, 0.2f };
        for (const D2D1::Matrix3x2F& m : { base, mirror })
        {
            ctx->SetTransform(m);
            for (int i = 0; i < 4; ++i)
            {
                m_solid->SetOpacity(glowAlpha[i] * eyes);
                ctx->DrawGeometry(m_eye.Get(), m_solid.Get(), glowWidths[i], m_roundStroke.Get());
            }
            m_eyeBrush->SetOpacity(eyes);
            ctx->FillGeometry(m_eye.Get(), m_eyeBrush.Get());
        }
    }
    ctx->PopAxisAlignedClip();

    // ---- Scan line (sp-scan): sweeps down with the reveal, fades over the last 15% ----
    const float scanU = t / kRevealTime;
    if (scanU < 1.0f)
    {
        const float scanAlpha = scanU < 0.85f ? 1.0f : 1.0f - (scanU - 0.85f) / 0.15f;
        const float lineY = kViewY + kViewSize * EaseOutExpo(scanU);
        const float left = kViewX - kCssScanOverhang * unitsPerCss, right = kViewX + kViewSize + kCssScanOverhang * unitsPerCss;
        const float thick = kCssScanHeight * unitsPerCss;
        ctx->SetTransform(D2D1::Matrix3x2F::Scale(w / kViewSize, h / kViewSize) *
                          D2D1::Matrix3x2F::Translation(x - kViewX * w / kViewSize, y - kViewY * h / kViewSize));
        // box-shadow: 0 0 12px #00b4ff
        for (int i = 3; i >= 1; --i)
        {
            const float g = kCssScanGlow * unitsPerCss * static_cast<float>(i) / 3.0f;
            m_solid->SetOpacity(scanAlpha * 0.12f);
            ctx->FillRoundedRectangle({ { left - g, lineY - g, right + g, lineY + thick + g }, g, g }, m_solid.Get());
        }
        m_scanBrush->SetStartPoint({ left, 0 });
        m_scanBrush->SetEndPoint({ right, 0 });
        m_scanBrush->SetOpacity(scanAlpha);
        ctx->FillRectangle({ left, lineY, right, lineY + thick }, m_scanBrush.Get());
    }

    // ---- Loading bar (sp-bar): fills over 1 s, then fades ---------------------------
    const float barAlpha = t < kBarTime ? 1.0f : 1.0f - (t - kBarTime) / kBarFade;
    if (barAlpha > 0.0f)
    {
        ctx->SetTransform(D2D1::Matrix3x2F::Identity());
        const float px = w / kCssLogo; // DIPs per CSS pixel at this logo size
        const float bw = kCssBarWidth * px, bh = std::max(kCssBarHeight * px, 1.0f);
        const float bx = x + (w - bw) * 0.5f, by = y + h + kCssBarGap * px;
        m_solid->SetColor(Hex(0x1F1F23));
        m_solid->SetOpacity(barAlpha);
        ctx->FillRectangle({ bx, by, bx + bw, by + bh }, m_solid.Get());
        m_solid->SetColor(Hex(0x00B4FF));
        ctx->FillRectangle({ bx, by, bx + bw * EaseInOut(t / kBarTime), by + bh }, m_solid.Get());
    }

    m_solid->SetOpacity(1.0f);
    ctx->PopLayer();
    ctx->SetTransform(D2D1::Matrix3x2F::Identity());
}
