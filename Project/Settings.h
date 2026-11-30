// Settings.h: every configurable preference in one plain struct.
//
// Change fields at runtime, then call ApplySettings() in Main.cpp (window and
// font changes need it). The other fields are read every frame. All sizes and
// positions are DIPs (1/96 inch); the renderer scales them to the monitor DPI.

#pragma once

#include <cstdint>
#include <string>

// Straight-alpha RGBA color, components 0..1.
struct Color
{
    float r = 1.0f, g = 1.0f, b = 1.0f, a = 1.0f;

    // Color::Hex(0xRRGGBB, alpha)
    static constexpr Color Hex(std::uint32_t rgb, float alpha = 1.0f)
    {
        return { ((rgb >> 16) & 0xFF) / 255.0f, ((rgb >> 8) & 0xFF) / 255.0f, (rgb & 0xFF) / 255.0f, alpha };
    }
    constexpr Color WithAlpha(float alpha) const { return { r, g, b, alpha }; }
};

struct Settings
{
    // Window / display
    int monitorIndex = 0;          // index into Window::GetMonitors(); 0 = primary
    bool fullscreen = true;        // borderless fullscreen at the monitor's native resolution
    int windowWidth = 1280;        // windowed-mode client size (DIPs)
    int windowHeight = 720;
    bool vsync = true;
    int fpsLimit = 0;              // 0 = unlimited (only used when vsync is off)
    Color background = { 0.0f, 0.0f, 0.0f, 1.0f };

    // Default text style
    std::wstring fontFamily = L"Segoe UI";
    float fontSize = 18.0f;
    int fontWeight = 400;          // 100..900, 700 = bold

    // NULLFACE logo
    bool logoEnabled = true;
    bool logoCentered = true;      // true: centre in the window, ignoring logoX/logoY
    float logoX = 40.0f;           // top-left when not centred
    float logoY = 40.0f;
    float logoWidth = 160.0f;      // drawn in the largest square that fits width x height
    float logoHeight = 160.0f;
    float logoOpacity = 1.0f;
    float logoSpeed = 1.0f;        // animation speed multiplier
    bool logoLoop = true;          // after the intro, keep the ambient effects running (float, eye glow, sheen, scan line)
    bool logoTilt = false;         // lean in 3D towards the mouse cursor, as on the site (off: the logo stays put)

    // Logo glitch: slices of the logo jump sideways in two colours while it jolts
    bool logoGlitch = true;
    float logoGlitchInterval = 5.6f;                  // seconds between glitches (site: 5.6)
    float logoGlitchSize = 4.0f;                      // how far the slices jump, in DIPs (site: 4)
    float logoGlitchOpacity = 0.85f;                  // strength of the coloured slices, 0..1 (site: 0.85)
    Color logoGlitchColorA = Color::Hex(0x00B4FF);    // the two slice colours
    Color logoGlitchColorB = Color::Hex(0xF2555A);
};
