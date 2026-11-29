// Logo.h: the animated NULLFACE logo, drawn natively with Direct2D.
//
// The vector paths, gradients and animation timings are taken from the
// splash screen on nullface.dev and embedded in Logo.cpp (no image files,
// no browser):
//   0.00-0.60 s  the logo reveals top-to-bottom while scaling 0.94 -> 1,
//                with a glowing blue scan line sweeping down
//   0.45-0.95 s  the eyes flicker on (1, 0.15, 1, 0.4, 1)
//   0.00-1.00 s  the loading bar under the logo fills
// After the intro the bar fades and the logo stays. With Settings::logoLoop
// it later plays the site's exit animation (scale up + fade) and starts again.

#pragma once

#include "Draw.h"

class Logo
{
public:
    bool Init(Draw& draw);
    void Update(float deltaSeconds, const Settings& settings);
    void Render(Draw& draw, const Settings& settings);
    void Restart() { m_time = 0.0f; }

private:
    bool CreateDeviceResources(Draw& draw);

    float m_time = 0.0f;
    std::uint32_t m_generation = 0;

    // Device-independent (built once from the embedded SVG paths)
    ComPtr<ID2D1PathGeometry> m_face;   // left half: mask shape minus the eye socket cut
    ComPtr<ID2D1PathGeometry> m_blade;
    ComPtr<ID2D1PathGeometry> m_eye;
    ComPtr<ID2D1StrokeStyle> m_roundStroke;

    // Device-dependent (recreated when the GPU device changes)
    ComPtr<ID2D1LinearGradientBrush> m_leftBrush, m_rightBrush, m_bladeBrush, m_eyeBrush, m_scanBrush;
    ComPtr<ID2D1SolidColorBrush> m_solid;
};
