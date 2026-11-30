// Draw.h: Direct3D 11 device + swap chain, with Direct2D/DirectWrite drawing on top.
//
// Direct3D 11 owns the device and a flip-model swap chain. Direct2D renders
// into the swap chain's back buffer on the same device, which gives
// anti-aliased shapes, images and DirectWrite text with no shader code. The
// Direct2D context uses the window DPI, so every coordinate below is in DIPs
// (1/96 inch) and looks the same size on every monitor.
//
// Frame:  BeginFrame(clearColor) -> draw calls -> EndFrame(vsync, fpsLimit)

#pragma once

#include "Settings.h"

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>

#include <d2d1_1.h>
#include <d3d11.h>
#include <dwrite_3.h>
#include <dxgi1_2.h>
#include <wincodec.h>
#include <wrl/client.h>

#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

// <windows.h> defines these as macros; they would rename our methods.
#undef DrawText
#undef LoadImage

using Microsoft::WRL::ComPtr;

enum class TextAlign { Left, Center, Right };

struct TextStyle
{
    std::wstring family;          // empty = default font family
    float size = 0.0f;            // 0 = default size (DIPs)
    int weight = 0;               // 0 = default weight
    bool italic = false;
    TextAlign align = TextAlign::Left;
};

class Draw
{
public:
    ~Draw() { Shutdown(); }

    bool Init(HWND hwnd, UINT width, UINT height, UINT dpi);
    void Shutdown();
    // Call when the window size or DPI changed.
    void Resize(UINT width, UINT height, UINT dpi);

    bool BeginFrame(const Color& clear);
    void EndFrame(bool vsync, int fpsLimit);

    // Size of the drawing surface in DIPs.
    float Width() const { return m_widthDip; }
    float Height() const { return m_heightDip; }

    // ---- Shapes (DIPs; opacity comes from color.a) ----
    void Clear(const Color& color);
    void Line(float x1, float y1, float x2, float y2, const Color& color, float thickness = 1.0f);
    void Rect(float x, float y, float w, float h, const Color& color, float thickness = 1.0f);
    void FillRect(float x, float y, float w, float h, const Color& color);
    void RoundedRect(float x, float y, float w, float h, float radius, const Color& color, float thickness = 1.0f);
    void FillRoundedRect(float x, float y, float w, float h, float radius, const Color& color);
    void Circle(float cx, float cy, float radius, const Color& color, float thickness = 1.0f);
    void FillCircle(float cx, float cy, float radius, const Color& color);
    void Triangle(float x1, float y1, float x2, float y2, float x3, float y3, const Color& color, float thickness = 1.0f);
    void FillTriangle(float x1, float y1, float x2, float y2, float x3, float y3, const Color& color);

    // ---- Text ----
    // `x` is the left edge, centre or right edge depending on style.align; `y` is the top.
    void Text(std::wstring_view text, float x, float y, const Color& color, const TextStyle& style = {});
    // Width/height of `text` in DIPs.
    D2D1_SIZE_F MeasureText(std::wstring_view text, const TextStyle& style = {});
    void SetDefaultFont(const std::wstring& family, float size, int weight);
    // Registers a .ttf/.otf file so its family names can be used in TextStyle. Returns false on failure.
    bool LoadFont(const std::wstring& path);

    // ---- Images (PNG/JPEG/BMP/... via WIC) ----
    // Returns an image id (> 0), or 0 on failure. Images are cached.
    int LoadImage(const std::wstring& path);
    int LoadImageFromMemory(std::span<const std::byte> encoded);
    // Straight-alpha 0xAARRGGBB pixels, row by row.
    int CreateImage(const std::uint32_t* argb, UINT width, UINT height);
    void Image(int id, float x, float y, float w, float h, float opacity = 1.0f);

    // For custom Direct2D drawing (the logo). Valid between BeginFrame and EndFrame.
    ID2D1DeviceContext* Context() const { return m_ctx.Get(); }
    ID2D1Factory1* Factory() const { return m_factory.Get(); }
    HWND Window() const { return m_hwnd; }
    // Increments whenever the GPU device was recreated (device-dependent resources must be rebuilt).
    std::uint32_t DeviceGeneration() const { return m_generation; }

private:
    bool CreateDevice();
    bool CreateTarget();
    void ReleaseDevice();
    ID2D1SolidColorBrush* Brush(const Color& color);
    IDWriteTextFormat* Format(const TextStyle& style);
    ComPtr<IDWriteTextLayout> Layout(std::wstring_view text, const TextStyle& style);
    int AddImage(ComPtr<IWICBitmap> pixels);

    HWND m_hwnd = nullptr;
    UINT m_width = 0, m_height = 0, m_dpi = 96;
    float m_widthDip = 0.0f, m_heightDip = 0.0f;
    bool m_tearing = false;
    bool m_inFrame = false;
    std::uint32_t m_generation = 0;

    // Device-independent
    ComPtr<ID2D1Factory1> m_factory;
    ComPtr<IDWriteFactory5> m_dwrite;
    ComPtr<IWICImagingFactory> m_wic;
    ComPtr<IDWriteFontSetBuilder1> m_fontSetBuilder;
    ComPtr<IDWriteFontCollection1> m_customFonts;
    std::unordered_map<std::wstring, ComPtr<IDWriteTextFormat>> m_formats;
    std::wstring m_defaultFamily = L"Segoe UI";
    float m_defaultSize = 18.0f;
    int m_defaultWeight = 400;

    // Device-dependent
    ComPtr<ID3D11Device> m_device;
    ComPtr<ID3D11DeviceContext> m_d3dContext;
    ComPtr<IDXGISwapChain1> m_swapChain;
    ComPtr<ID2D1Device> m_d2dDevice;
    ComPtr<ID2D1DeviceContext> m_ctx;
    ComPtr<ID2D1Bitmap1> m_target;
    ComPtr<ID2D1SolidColorBrush> m_brush;

    struct ImageEntry
    {
        ComPtr<IWICBitmap> pixels;     // decoded, device-independent (kept for device recreation)
        ComPtr<ID2D1Bitmap> bitmap;    // GPU copy, created on demand
    };
    std::vector<ImageEntry> m_images;
    std::unordered_map<std::wstring, int> m_imagePaths;

    // Frame limiter
    HANDLE m_timer = nullptr;
    LARGE_INTEGER m_nextFrame{};
};
