// Logo.h: the animated NULLFACE mask from the nullface.dev home page, drawn
// natively with Direct2D.
//
// The vector paths, gradients, timings and easing curves are taken from the
// hero on nullface.dev and embedded in Logo.cpp (no image files, no browser):
//   0.10-0.81 s  four corner brackets settle around the logo
//   0.25-0.95 s  the two halves slide in from the sides
//   0.75-1.55 s  the centre seam draws top to bottom
//   0.85-1.55 s  the cheek blades slide up into place
//   1.30-1.70 s  a soft blue glow fades in behind the logo
//   1.40-2.10 s  the eyes flicker on (0, 1, 0.15, 1, 0.4, 1) and the two
//                captions under the logo decode
// After that the logo stays on screen for good. While Settings::logoLoop is
// on it floats, the eye glow breathes, and a sheen and a scan line sweep
// across every 4.8 s.
//
// The glitch (Settings::logoGlitch...) is the site's: every 5.6 s horizontal
// slices of the logo jump sideways in two colours while the whole mask jolts.
// Interval, size, strength and colours are settings.
//
// With Settings::logoTilt the mask also leans in 3D towards the mouse cursor,
// as on the site. It is off by default, so the logo stays where it is put.
//
// It is drawn in the largest square that fits logoWidth x logoHeight. The
// site shows it 380-440 px wide; the captions are hidden when the logo is
// too small for them to be readable.

#pragma once

#include "Draw.h"

class Logo
{
public:
    bool Init(Draw& draw);
    void Update(float deltaSeconds, const Settings& settings);
    void Render(Draw& draw, const Settings& settings);
    void Restart() { m_time = 0.0; }

private:
    bool CreateDeviceResources(Draw& draw);
    void DrawMask(ID2D1DeviceContext* ctx, const D2D1::Matrix3x2F& view, const Settings& settings, float glitchUnit);

    double m_time = 0.0;                        // seconds since the animation started
    HWND m_hwnd = nullptr;
    float m_pointerX = 0.0f, m_pointerY = 0.0f; // cursor in the window, -1..1
    float m_tiltX = 0.0f, m_tiltY = 0.0f;       // spring-smoothed rotation (degrees)
    float m_tiltSpeedX = 0.0f, m_tiltSpeedY = 0.0f;
    std::uint32_t m_generation = 0;

    // Device-independent (built once from the embedded SVG paths)
    ComPtr<ID2D1PathGeometry> m_face;   // left half: mask shape minus the eye socket cut
    ComPtr<ID2D1PathGeometry> m_blade;
    ComPtr<ID2D1PathGeometry> m_eye;
    ComPtr<ID2D1PathGeometry> m_metal;  // both halves and blades: the sheen and glitch silhouette
    ComPtr<ID2D1StrokeStyle> m_roundStroke;

    // Device-dependent (recreated when the GPU device changes)
    ComPtr<ID2D1LinearGradientBrush> m_leftBrush, m_rightBrush, m_bladeBrush, m_eyeBrush, m_sheenBrush, m_scanBrush;
    ComPtr<ID2D1RadialGradientBrush> m_glowBrush;
    ComPtr<ID2D1SolidColorBrush> m_solid;
    ComPtr<ID2D1Bitmap1> m_group;       // the mask is drawn here first, then placed (and tilted) on screen
};
