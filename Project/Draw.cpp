#include "Draw.h"

#include <dxgi1_5.h>

#include <algorithm>
#include <cmath>
#include <cwchar>


namespace
{
    constexpr DXGI_FORMAT kFormat = DXGI_FORMAT_B8G8R8A8_UNORM; // required for Direct2D interop

    D2D1_COLOR_F ToD2D(const Color& c) { return { c.r, c.g, c.b, c.a }; }

    bool IsDeviceLost(HRESULT hr)
    {
        return hr == DXGI_ERROR_DEVICE_REMOVED || hr == DXGI_ERROR_DEVICE_RESET || hr == D2DERR_RECREATE_TARGET;
    }
}

// ---- Lifetime -----------------------------------------------------------------------

bool Draw::Init(HWND hwnd, UINT width, UINT height, UINT dpi)
{
    m_hwnd = hwnd;
    m_width = std::max(width, 1u);
    m_height = std::max(height, 1u);
    m_dpi = dpi ? dpi : 96;

    // Device-independent factories.
    if (FAILED(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED)))
        return false;
    D2D1_FACTORY_OPTIONS options{};
#if defined(_DEBUG)
    options.debugLevel = D2D1_DEBUG_LEVEL_WARNING;
#endif
    if (FAILED(D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, __uuidof(ID2D1Factory1), &options,
                                 reinterpret_cast<void**>(m_factory.GetAddressOf()))) ||
        FAILED(DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory5),
                                   reinterpret_cast<IUnknown**>(m_dwrite.GetAddressOf()))) ||
        FAILED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&m_wic))))
        return false;

    // Frame limiter timer (high resolution where available, Windows 10 1803+).
    m_timer = CreateWaitableTimerExW(nullptr, nullptr, CREATE_WAITABLE_TIMER_HIGH_RESOLUTION, TIMER_ALL_ACCESS);
    if (!m_timer)
        m_timer = CreateWaitableTimerExW(nullptr, nullptr, 0, TIMER_ALL_ACCESS);

    return CreateDevice();
}

void Draw::Shutdown()
{
    ReleaseDevice();
    m_images.clear();
    m_imagePaths.clear();
    m_formats.clear();
    m_customFonts.Reset();
    m_fontSetBuilder.Reset();
    m_wic.Reset();
    m_dwrite.Reset();
    const bool hadFactory = m_factory != nullptr;
    m_factory.Reset();
    if (m_timer)
    {
        CloseHandle(m_timer);
        m_timer = nullptr;
    }
    if (hadFactory)
        CoUninitialize();
}

bool Draw::CreateDevice()
{
    UINT flags = D3D11_CREATE_DEVICE_BGRA_SUPPORT;
#if defined(_DEBUG)
    flags |= D3D11_CREATE_DEVICE_DEBUG;
#endif
    const D3D_FEATURE_LEVEL levels[] = { D3D_FEATURE_LEVEL_11_1, D3D_FEATURE_LEVEL_11_0, D3D_FEATURE_LEVEL_10_1 };
    HRESULT hr = D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, flags, levels, ARRAYSIZE(levels),
                                   D3D11_SDK_VERSION, &m_device, nullptr, &m_d3dContext);
    if (FAILED(hr) && (flags & D3D11_CREATE_DEVICE_DEBUG)) // debug layer not installed
        hr = D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, D3D11_CREATE_DEVICE_BGRA_SUPPORT, levels,
                               ARRAYSIZE(levels), D3D11_SDK_VERSION, &m_device, nullptr, &m_d3dContext);
    if (FAILED(hr)) // no usable GPU: software rasterizer
        hr = D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_WARP, nullptr, D3D11_CREATE_DEVICE_BGRA_SUPPORT, levels,
                               ARRAYSIZE(levels), D3D11_SDK_VERSION, &m_device, nullptr, &m_d3dContext);
    if (FAILED(hr))
        return false;

    ComPtr<IDXGIDevice> dxgiDevice;
    ComPtr<IDXGIAdapter> adapter;
    ComPtr<IDXGIFactory2> dxgiFactory;
    if (FAILED(m_device.As(&dxgiDevice)) || FAILED(dxgiDevice->GetAdapter(&adapter)) ||
        FAILED(adapter->GetParent(IID_PPV_ARGS(&dxgiFactory))))
        return false;

    // Tearing support lets "vsync off" present immediately on variable-refresh displays.
    ComPtr<IDXGIFactory5> factory5;
    BOOL tearing = FALSE;
    if (SUCCEEDED(dxgiFactory.As(&factory5)))
        factory5->CheckFeatureSupport(DXGI_FEATURE_PRESENT_ALLOW_TEARING, &tearing, sizeof(tearing));
    m_tearing = tearing == TRUE;

    DXGI_SWAP_CHAIN_DESC1 sd{};
    sd.Width = m_width;
    sd.Height = m_height;
    sd.Format = kFormat;
    sd.SampleDesc.Count = 1;
    sd.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    sd.BufferCount = 2;
    sd.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD;
    sd.AlphaMode = DXGI_ALPHA_MODE_IGNORE; // opaque window
    sd.Flags = m_tearing ? DXGI_SWAP_CHAIN_FLAG_ALLOW_TEARING : 0;
    if (FAILED(dxgiFactory->CreateSwapChainForHwnd(m_device.Get(), m_hwnd, &sd, nullptr, nullptr, &m_swapChain)))
        return false;
    dxgiFactory->MakeWindowAssociation(m_hwnd, DXGI_MWA_NO_ALT_ENTER);

    // Direct2D on the same device.
    if (FAILED(m_factory->CreateDevice(dxgiDevice.Get(), &m_d2dDevice)) ||
        FAILED(m_d2dDevice->CreateDeviceContext(D2D1_DEVICE_CONTEXT_OPTIONS_NONE, &m_ctx)))
        return false;
    m_ctx->SetTextAntialiasMode(D2D1_TEXT_ANTIALIAS_MODE_GRAYSCALE);
    if (FAILED(m_ctx->CreateSolidColorBrush(D2D1::ColorF(D2D1::ColorF::White), &m_brush)))
        return false;

    ++m_generation;
    return CreateTarget();
}

bool Draw::CreateTarget()
{
    ComPtr<IDXGISurface> surface;
    if (FAILED(m_swapChain->GetBuffer(0, IID_PPV_ARGS(&surface))))
        return false;
    const float dpi = static_cast<float>(m_dpi);
    const D2D1_BITMAP_PROPERTIES1 props = D2D1::BitmapProperties1(
        D2D1_BITMAP_OPTIONS_TARGET | D2D1_BITMAP_OPTIONS_CANNOT_DRAW,
        D2D1::PixelFormat(kFormat, D2D1_ALPHA_MODE_IGNORE), dpi, dpi);
    if (FAILED(m_ctx->CreateBitmapFromDxgiSurface(surface.Get(), &props, &m_target)))
        return false;
    m_ctx->SetTarget(m_target.Get());
    m_ctx->SetDpi(dpi, dpi);
    m_widthDip = static_cast<float>(m_width) * 96.0f / dpi;
    m_heightDip = static_cast<float>(m_height) * 96.0f / dpi;
    return true;
}

void Draw::ReleaseDevice()
{
    if (m_ctx)
        m_ctx->SetTarget(nullptr);
    m_target.Reset();
    m_brush.Reset();
    for (ImageEntry& image : m_images)
        image.bitmap.Reset(); // recreated from the WIC pixels on next use
    m_ctx.Reset();
    m_d2dDevice.Reset();
    m_swapChain.Reset();
    if (m_d3dContext)
    {
        m_d3dContext->ClearState();
        m_d3dContext->Flush();
    }
    m_d3dContext.Reset();
    m_device.Reset();
}

void Draw::Resize(UINT width, UINT height, UINT dpi)
{
    if (!m_swapChain || width == 0 || height == 0)
        return;
    m_width = width;
    m_height = height;
    m_dpi = dpi ? dpi : 96;

    // The back buffer may not be referenced while resizing.
    m_ctx->SetTarget(nullptr);
    m_target.Reset();
    const HRESULT hr = m_swapChain->ResizeBuffers(0, width, height, DXGI_FORMAT_UNKNOWN,
                                                  m_tearing ? DXGI_SWAP_CHAIN_FLAG_ALLOW_TEARING : 0);
    if (IsDeviceLost(hr) || FAILED(hr) || !CreateTarget())
    {
        ReleaseDevice();
        CreateDevice();
    }
}

// ---- Frame ----------------------------------------------------------------------------

bool Draw::BeginFrame(const Color& clear)
{
    if (!m_ctx && !CreateDevice()) // recover from a lost device
        return false;
    if (!m_target)
        return false;
    m_ctx->BeginDraw();
    m_ctx->SetTransform(D2D1::Matrix3x2F::Identity());
    m_ctx->Clear(ToD2D(clear.WithAlpha(1.0f)));
    m_inFrame = true;
    return true;
}

void Draw::EndFrame(bool vsync, int fpsLimit)
{
    if (!m_inFrame)
        return;
    m_inFrame = false;

    HRESULT hr = m_ctx->EndDraw();
    if (SUCCEEDED(hr))
    {
        const UINT flags = (!vsync && m_tearing) ? DXGI_PRESENT_ALLOW_TEARING : 0;
        hr = m_swapChain->Present(vsync ? 1 : 0, flags);
    }
    if (IsDeviceLost(hr))
    {
        // GPU reset / driver update: rebuild everything device-dependent next frame.
        ReleaseDevice();
        return;
    }

    // Optional frame cap (vsync already paces the loop).
    if (!vsync && fpsLimit > 0 && m_timer)
    {
        LARGE_INTEGER now, freq;
        QueryPerformanceCounter(&now);
        QueryPerformanceFrequency(&freq);
        const LONGLONG period = freq.QuadPart / fpsLimit;
        if (m_nextFrame.QuadPart == 0 || now.QuadPart - m_nextFrame.QuadPart > period)
            m_nextFrame.QuadPart = now.QuadPart; // first frame or fell behind: resync
        m_nextFrame.QuadPart += period;
        const LONGLONG wait = m_nextFrame.QuadPart - now.QuadPart;
        if (wait > 0)
        {
            LARGE_INTEGER due;
            due.QuadPart = -(wait * 10'000'000 / freq.QuadPart); // relative, 100 ns units
            if (SetWaitableTimerEx(m_timer, &due, 0, nullptr, nullptr, nullptr, 0))
                WaitForSingleObject(m_timer, INFINITE);
        }
    }
}

// ---- Shapes ---------------------------------------------------------------------------------

ID2D1SolidColorBrush* Draw::Brush(const Color& color)
{
    m_brush->SetColor(ToD2D(color)); // one cached brush, recoloured per call
    return m_brush.Get();
}

void Draw::Clear(const Color& color)
{
    m_ctx->Clear(ToD2D(color));
}

void Draw::Line(float x1, float y1, float x2, float y2, const Color& color, float thickness)
{
    m_ctx->DrawLine({ x1, y1 }, { x2, y2 }, Brush(color), thickness);
}

void Draw::Rect(float x, float y, float w, float h, const Color& color, float thickness)
{
    m_ctx->DrawRectangle({ x, y, x + w, y + h }, Brush(color), thickness);
}

void Draw::FillRect(float x, float y, float w, float h, const Color& color)
{
    m_ctx->FillRectangle({ x, y, x + w, y + h }, Brush(color));
}

void Draw::RoundedRect(float x, float y, float w, float h, float radius, const Color& color, float thickness)
{
    m_ctx->DrawRoundedRectangle({ { x, y, x + w, y + h }, radius, radius }, Brush(color), thickness);
}

void Draw::FillRoundedRect(float x, float y, float w, float h, float radius, const Color& color)
{
    m_ctx->FillRoundedRectangle({ { x, y, x + w, y + h }, radius, radius }, Brush(color));
}

void Draw::Circle(float cx, float cy, float radius, const Color& color, float thickness)
{
    m_ctx->DrawEllipse({ { cx, cy }, radius, radius }, Brush(color), thickness);
}

void Draw::FillCircle(float cx, float cy, float radius, const Color& color)
{
    m_ctx->FillEllipse({ { cx, cy }, radius, radius }, Brush(color));
}

void Draw::Triangle(float x1, float y1, float x2, float y2, float x3, float y3, const Color& color, float thickness)
{
    ID2D1SolidColorBrush* brush = Brush(color);
    m_ctx->DrawLine({ x1, y1 }, { x2, y2 }, brush, thickness);
    m_ctx->DrawLine({ x2, y2 }, { x3, y3 }, brush, thickness);
    m_ctx->DrawLine({ x3, y3 }, { x1, y1 }, brush, thickness);
}

void Draw::FillTriangle(float x1, float y1, float x2, float y2, float x3, float y3, const Color& color)
{
    ComPtr<ID2D1PathGeometry> path;
    ComPtr<ID2D1GeometrySink> sink;
    if (FAILED(m_factory->CreatePathGeometry(&path)) || FAILED(path->Open(&sink)))
        return;
    sink->BeginFigure({ x1, y1 }, D2D1_FIGURE_BEGIN_FILLED);
    const D2D1_POINT_2F rest[] = { { x2, y2 }, { x3, y3 } };
    sink->AddLines(rest, 2);
    sink->EndFigure(D2D1_FIGURE_END_CLOSED);
    if (SUCCEEDED(sink->Close()))
        m_ctx->FillGeometry(path.Get(), Brush(color));
}

// ---- Text ---------------------------------------------------------------------------------

void Draw::SetDefaultFont(const std::wstring& family, float size, int weight)
{
    m_defaultFamily = family.empty() ? L"Segoe UI" : family;
    m_defaultSize = size > 0.0f ? size : 18.0f;
    m_defaultWeight = weight > 0 ? weight : 400;
}

IDWriteTextFormat* Draw::Format(const TextStyle& style)
{
    const std::wstring& family = style.family.empty() ? m_defaultFamily : style.family;
    const float size = style.size > 0.0f ? style.size : m_defaultSize;
    const int weight = std::clamp(style.weight > 0 ? style.weight : m_defaultWeight, 1, 999);

    // Formats are cached per family/size/weight/style/alignment.
    wchar_t suffix[64];
    swprintf(suffix, 64, L"|%.2f|%d|%d|%d", static_cast<double>(size), weight, style.italic ? 1 : 0, static_cast<int>(style.align));
    const std::wstring key = family + suffix;
    if (const auto it = m_formats.find(key); it != m_formats.end())
        return it->second.Get();

    // Custom (LoadFont) families take precedence over installed ones.
    IDWriteFontCollection* collection = nullptr;
    UINT32 index = 0;
    BOOL exists = FALSE;
    if (m_customFonts && SUCCEEDED(m_customFonts->FindFamilyName(family.c_str(), &index, &exists)) && exists)
        collection = m_customFonts.Get();

    ComPtr<IDWriteTextFormat> format;
    if (FAILED(m_dwrite->CreateTextFormat(family.c_str(), collection, static_cast<DWRITE_FONT_WEIGHT>(weight),
                                          style.italic ? DWRITE_FONT_STYLE_ITALIC : DWRITE_FONT_STYLE_NORMAL,
                                          DWRITE_FONT_STRETCH_NORMAL, size, L"en-us", &format)))
        return nullptr;
    format->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
    format->SetTextAlignment(style.align == TextAlign::Center ? DWRITE_TEXT_ALIGNMENT_CENTER
                             : style.align == TextAlign::Right ? DWRITE_TEXT_ALIGNMENT_TRAILING
                                                               : DWRITE_TEXT_ALIGNMENT_LEADING);
    return (m_formats[key] = format).Get();
}

ComPtr<IDWriteTextLayout> Draw::Layout(std::wstring_view text, const TextStyle& style)
{
    ComPtr<IDWriteTextLayout> layout;
    if (IDWriteTextFormat* format = Format(style))
        m_dwrite->CreateTextLayout(text.data(), static_cast<UINT32>(text.size()), format, 0.0f, 0.0f, &layout);
    return layout;
}

void Draw::Text(std::wstring_view text, float x, float y, const Color& color, const TextStyle& style)
{
    if (text.empty())
        return;
    // A zero-width layout box: the alignment then anchors the text at x.
    if (const ComPtr<IDWriteTextLayout> layout = Layout(text, style))
        m_ctx->DrawTextLayout({ x, y }, layout.Get(), Brush(color), D2D1_DRAW_TEXT_OPTIONS_NONE);
}

D2D1_SIZE_F Draw::MeasureText(std::wstring_view text, const TextStyle& style)
{
    DWRITE_TEXT_METRICS metrics{};
    if (const ComPtr<IDWriteTextLayout> layout = Layout(text, style))
        layout->GetMetrics(&metrics);
    return { metrics.widthIncludingTrailingWhitespace, metrics.height };
}

bool Draw::LoadFont(const std::wstring& path)
{
    ComPtr<IDWriteFontFile> file;
    if (FAILED(m_dwrite->CreateFontFileReference(path.c_str(), nullptr, &file)))
        return false;
    BOOL supported = FALSE;
    DWRITE_FONT_FILE_TYPE fileType{};
    DWRITE_FONT_FACE_TYPE faceType{};
    UINT32 faces = 0;
    if (FAILED(file->Analyze(&supported, &fileType, &faceType, &faces)) || !supported)
        return false;

    if (!m_fontSetBuilder && FAILED(m_dwrite->CreateFontSetBuilder(&m_fontSetBuilder)))
        return false;
    ComPtr<IDWriteFontSet> set;
    ComPtr<IDWriteFontCollection1> collection;
    if (FAILED(m_fontSetBuilder->AddFontFile(file.Get())) || FAILED(m_fontSetBuilder->CreateFontSet(&set)) ||
        FAILED(m_dwrite->CreateFontCollectionFromFontSet(set.Get(), &collection)))
        return false;
    m_customFonts = collection;
    m_formats.clear(); // formats may now resolve to the new family
    return true;
}

// ---- Images ------------------------------------------------------------------------------------

int Draw::AddImage(ComPtr<IWICBitmap> pixels)
{
    m_images.push_back({ std::move(pixels), nullptr });
    return static_cast<int>(m_images.size()); // ids start at 1
}

int Draw::LoadImage(const std::wstring& path)
{
    if (const auto it = m_imagePaths.find(path); it != m_imagePaths.end())
        return it->second;

    ComPtr<IWICBitmapDecoder> decoder;
    ComPtr<IWICBitmapFrameDecode> frame;
    ComPtr<IWICFormatConverter> converter;
    ComPtr<IWICBitmap> pixels;
    if (FAILED(m_wic->CreateDecoderFromFilename(path.c_str(), nullptr, GENERIC_READ, WICDecodeMetadataCacheOnDemand, &decoder)) ||
        FAILED(decoder->GetFrame(0, &frame)) || FAILED(m_wic->CreateFormatConverter(&converter)) ||
        FAILED(converter->Initialize(frame.Get(), GUID_WICPixelFormat32bppPBGRA, WICBitmapDitherTypeNone, nullptr, 0.0,
                                     WICBitmapPaletteTypeMedianCut)) ||
        FAILED(m_wic->CreateBitmapFromSource(converter.Get(), WICBitmapCacheOnLoad, &pixels)))
        return 0;
    const int id = AddImage(std::move(pixels));
    m_imagePaths[path] = id;
    return id;
}

int Draw::LoadImageFromMemory(std::span<const std::byte> encoded)
{
    ComPtr<IWICStream> stream;
    ComPtr<IWICBitmapDecoder> decoder;
    ComPtr<IWICBitmapFrameDecode> frame;
    ComPtr<IWICFormatConverter> converter;
    ComPtr<IWICBitmap> pixels;
    if (encoded.empty() || FAILED(m_wic->CreateStream(&stream)) ||
        FAILED(stream->InitializeFromMemory(reinterpret_cast<BYTE*>(const_cast<std::byte*>(encoded.data())),
                                            static_cast<DWORD>(encoded.size()))) ||
        FAILED(m_wic->CreateDecoderFromStream(stream.Get(), nullptr, WICDecodeMetadataCacheOnLoad, &decoder)) ||
        FAILED(decoder->GetFrame(0, &frame)) || FAILED(m_wic->CreateFormatConverter(&converter)) ||
        FAILED(converter->Initialize(frame.Get(), GUID_WICPixelFormat32bppPBGRA, WICBitmapDitherTypeNone, nullptr, 0.0,
                                     WICBitmapPaletteTypeMedianCut)) ||
        FAILED(m_wic->CreateBitmapFromSource(converter.Get(), WICBitmapCacheOnLoad, &pixels)))
        return 0;
    return AddImage(std::move(pixels));
}

int Draw::CreateImage(const std::uint32_t* argb, UINT width, UINT height)
{
    if (!argb || width == 0 || height == 0)
        return 0;
    // WIC premultiplies for us when converting BGRA (straight) to PBGRA.
    ComPtr<IWICBitmap> straight;
    ComPtr<IWICFormatConverter> converter;
    ComPtr<IWICBitmap> pixels;
    if (FAILED(m_wic->CreateBitmapFromMemory(width, height, GUID_WICPixelFormat32bppBGRA, width * 4, width * height * 4,
                                             reinterpret_cast<BYTE*>(const_cast<std::uint32_t*>(argb)), &straight)) ||
        FAILED(m_wic->CreateFormatConverter(&converter)) ||
        FAILED(converter->Initialize(straight.Get(), GUID_WICPixelFormat32bppPBGRA, WICBitmapDitherTypeNone, nullptr, 0.0,
                                     WICBitmapPaletteTypeMedianCut)) ||
        FAILED(m_wic->CreateBitmapFromSource(converter.Get(), WICBitmapCacheOnLoad, &pixels)))
        return 0;
    return AddImage(std::move(pixels));
}

void Draw::Image(int id, float x, float y, float w, float h, float opacity)
{
    if (id <= 0 || id > static_cast<int>(m_images.size()))
        return;
    ImageEntry& image = m_images[static_cast<size_t>(id - 1)];
    if (!image.bitmap && FAILED(m_ctx->CreateBitmapFromWicBitmap(image.pixels.Get(), nullptr, &image.bitmap)))
        return;
    m_ctx->DrawBitmap(image.bitmap.Get(), { x, y, x + w, y + h }, opacity, D2D1_BITMAP_INTERPOLATION_MODE_LINEAR);
}
