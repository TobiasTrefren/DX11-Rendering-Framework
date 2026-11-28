// Font.cpp: DirectWrite layout, Direct2D glyph rasterization into a shared D3D11 atlas,
// layout cache and custom font collections.

#include "Font.h"

#include "../Core/Logger.h"
#include "../Core/StringUtils.h"

#include <d2d1_1.h>
#include <dwrite_3.h>

#if defined(_MSC_VER)
#pragma comment(lib, "d2d1.lib")
#pragma comment(lib, "dwrite.lib")
#endif

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstring>
#include <system_error>
#include <unordered_map>
#include <utility>

namespace Gfx
{
    namespace
    {
        constexpr int kAtlasSize = 2048;
        constexpr float kInvAtlasSize = 1.0f / static_cast<float>(kAtlasSize);
        constexpr int kWhiteBlockSize = 4;
        constexpr int kGlyphPad = 1;
        constexpr int kGlyphGap = 2;
        constexpr float kHugeExtent = 1.0e6f;
        constexpr std::uint64_t kEvictInterval = 60;
        constexpr std::size_t kEvictThreshold = 256;
        constexpr std::uint64_t kEvictAge = 120;

        std::wstring LocalizedName(IDWriteLocalizedStrings* strings)
        {
            if (!strings || strings->GetCount() == 0)
                return {};
            UINT32 index = 0;
            BOOL exists = FALSE;
            if (FAILED(strings->FindLocaleName(L"en-us", &index, &exists)) || !exists)
                index = 0;
            UINT32 length = 0;
            if (FAILED(strings->GetStringLength(index, &length)))
                return {};
            std::wstring name(static_cast<std::size_t>(length) + 1, L'\0');
            if (FAILED(strings->GetString(index, name.data(), length + 1)))
                return {};
            name.resize(length);
            return name;
        }

        std::wstring FamilyName(IDWriteFontFamily* family)
        {
            ComPtr<IDWriteLocalizedStrings> names;
            if (!family || FAILED(family->GetFamilyNames(&names)))
                return {};
            return LocalizedName(names.Get());
        }

        bool FindFamily(IDWriteFontCollection* collection, const wchar_t* name, ComPtr<IDWriteFontFamily>& family)
        {
            if (!collection)
                return false;
            UINT32 index = 0;
            BOOL exists = FALSE;
            if (FAILED(collection->FindFamilyName(name, &index, &exists)) || !exists)
                return false;
            return SUCCEEDED(collection->GetFontFamily(index, &family));
        }

        std::uint64_t Fnv1a(std::uint64_t hash, const void* data, std::size_t size) noexcept
        {
            const auto* bytes = static_cast<const unsigned char*>(data);
            for (std::size_t i = 0; i < size; ++i)
            {
                hash ^= bytes[i];
                hash *= 1099511628211ull;
            }
            return hash;
        }

        DWRITE_TEXT_ALIGNMENT ToDWrite(TextAlign align) noexcept
        {
            switch (align)
            {
            case TextAlign::Center: return DWRITE_TEXT_ALIGNMENT_CENTER;
            case TextAlign::Right:  return DWRITE_TEXT_ALIGNMENT_TRAILING;
            default:                return DWRITE_TEXT_ALIGNMENT_LEADING;
            }
        }
    }

    // =====================================================================
    // Impl
    // =====================================================================
    struct FontManager::Impl
    {
        // Receives positioned glyph runs from IDWriteTextLayout::Draw. It is a
        // member of Impl (never heap-allocated through COM), so AddRef/Release
        // return fixed counts and the object lives exactly as long as Impl.
        class TextSink final : public IDWriteTextRenderer
        {
        public:
            explicit TextSink(Impl& owner) noexcept : m_owner(owner) {}

            HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** object) override
            {
                if (!object)
                    return E_POINTER;
                if (riid == __uuidof(IUnknown) || riid == __uuidof(IDWritePixelSnapping) ||
                    riid == __uuidof(IDWriteTextRenderer))
                {
                    *object = static_cast<IDWriteTextRenderer*>(this);
                    return S_OK;
                }
                *object = nullptr;
                return E_NOINTERFACE;
            }
            ULONG STDMETHODCALLTYPE AddRef() override { return 1; }
            ULONG STDMETHODCALLTYPE Release() override { return 1; }

            HRESULT STDMETHODCALLTYPE IsPixelSnappingDisabled(void*, BOOL* isDisabled) override
            {
                if (!isDisabled)
                    return E_POINTER;
                *isDisabled = FALSE;
                return S_OK;
            }
            HRESULT STDMETHODCALLTYPE GetCurrentTransform(void*, DWRITE_MATRIX* transform) override
            {
                if (!transform)
                    return E_POINTER;
                *transform = DWRITE_MATRIX{ 1.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f };
                return S_OK;
            }
            HRESULT STDMETHODCALLTYPE GetPixelsPerDip(void*, FLOAT* pixelsPerDip) override
            {
                if (!pixelsPerDip)
                    return E_POINTER;
                *pixelsPerDip = 1.0f; // formats are created in pixels
                return S_OK;
            }

            HRESULT STDMETHODCALLTYPE DrawGlyphRun(void*, FLOAT baselineX, FLOAT baselineY, DWRITE_MEASURING_MODE mode,
                                                   const DWRITE_GLYPH_RUN* run, const DWRITE_GLYPH_RUN_DESCRIPTION*,
                                                   IUnknown*) override
            {
                return m_owner.EmitGlyphRun(baselineX, baselineY, mode, run);
            }
            HRESULT STDMETHODCALLTYPE DrawUnderline(void*, FLOAT baselineX, FLOAT baselineY,
                                                    const DWRITE_UNDERLINE* underline, IUnknown*) override
            {
                if (!underline)
                    return S_OK;
                const bool rtl = underline->readingDirection == DWRITE_READING_DIRECTION_RIGHT_TO_LEFT;
                m_owner.EmitLine(rtl ? baselineX - underline->width : baselineX, baselineY + underline->offset,
                                 underline->width, underline->thickness);
                return S_OK;
            }
            HRESULT STDMETHODCALLTYPE DrawStrikethrough(void*, FLOAT baselineX, FLOAT baselineY,
                                                        const DWRITE_STRIKETHROUGH* strike, IUnknown*) override
            {
                if (!strike)
                    return S_OK;
                const bool rtl = strike->readingDirection == DWRITE_READING_DIRECTION_RIGHT_TO_LEFT;
                m_owner.EmitLine(rtl ? baselineX - strike->width : baselineX, baselineY + strike->offset,
                                 strike->width, strike->thickness);
                return S_OK;
            }
            HRESULT STDMETHODCALLTYPE DrawInlineObject(void*, FLOAT, FLOAT, IDWriteInlineObject*, BOOL, BOOL,
                                                       IUnknown*) override
            {
                // The manager never attaches inline objects to its layouts, so
                // there is nothing to draw here.
                return S_OK;
            }

        private:
            Impl& m_owner;
        };

        struct GlyphKey
        {
            IDWriteFontFace* Face = nullptr; // kept alive by GlyphEntry::Face
            std::uint32_t EmSize64 = 0;      // em size in 1/64 pixel
            std::uint16_t Glyph = 0;
            bool AntiAliased = true;
            bool operator==(const GlyphKey&) const = default;
        };
        struct GlyphKeyHash
        {
            std::size_t operator()(const GlyphKey& k) const noexcept
            {
                std::uint64_t h = 1469598103934665603ull;
                h = Fnv1a(h, &k.Face, sizeof(k.Face));
                h = Fnv1a(h, &k.EmSize64, sizeof(k.EmSize64));
                h = Fnv1a(h, &k.Glyph, sizeof(k.Glyph));
                const unsigned char aa = k.AntiAliased ? 1 : 0;
                h = Fnv1a(h, &aa, 1);
                return static_cast<std::size_t>(h);
            }
        };
        struct GlyphEntry
        {
            ComPtr<IDWriteFontFace> Face;
            float OffsetX = 0.0f, OffsetY = 0.0f; // relative to the rounded pen origin
            float Width = 0.0f, Height = 0.0f;    // 0 => nothing to draw (whitespace)
            Rect UV;
        };

        struct LayoutEntry
        {
            std::string Text;
            std::uint32_t FontId = 0;
            TextAlign Align = TextAlign::Left;
            std::uint32_t MaxWidthBits = 0;
            bool HasQuads = false;
            std::vector<GlyphQuad> Quads;
            TextMetrics Metrics;
            std::uint64_t LastUsedFrame = 0;
            std::uint64_t Generation = 0;

            [[nodiscard]] bool Matches(std::uint32_t fontId, TextAlign align, std::uint32_t bits,
                                       std::string_view text) const noexcept
            {
                return FontId == fontId && Align == align && MaxWidthBits == bits && Text == text;
            }
        };

        struct Shelf
        {
            int Y = 0, Height = 0, X = 0;
        };

        struct LoadedFile
        {
            std::wstring Path;
            std::vector<std::string> Families;
        };

        explicit Impl(Renderer& r) : renderer(r), sink(*this) {}

        Renderer& renderer;
        bool registered = false;

        // Device-independent
        ComPtr<IDWriteFactory1> factory;
        ComPtr<IDWriteFactory5> factory5; // null on pre-1703 Windows 10 => no custom fonts
        ComPtr<IDWriteFontCollection> system;
        ComPtr<IDWriteFontCollection1> custom;
        std::vector<ComPtr<IDWriteFontFile>> customFiles;
        std::vector<LoadedFile> loadedFiles;
        ComPtr<ID2D1Factory1> d2dFactory;

        // Device-dependent
        ComPtr<ID2D1Device> d2dDevice;
        ComPtr<ID2D1DeviceContext> d2dContext;
        ComPtr<ID3D11Texture2D> atlas;
        ComPtr<ID3D11ShaderResourceView> atlasSRV;
        ComPtr<ID2D1Bitmap1> target;
        ComPtr<ID2D1SolidColorBrush> white;

        // Atlas packing
        std::vector<Shelf> shelves;
        int nextShelfY = 0;
        std::uint64_t generation = 0;
        std::unordered_map<GlyphKey, GlyphEntry, GlyphKeyHash> glyphs;

        // Layout cache
        std::unordered_map<std::uint64_t, LayoutEntry> layouts;
        std::uint64_t frame = 0;

        // Per-call scratch (reused, no per-frame allocations once warmed up)
        std::wstring utf16;
        std::vector<GlyphQuad> quads;
        TextSink sink;
        const Font* currentFont = nullptr;
        bool drawing = false;
        bool atlasFull = false;
        bool warnedAtlasFull = false;

        // ---------------------------------------------------------------
        void ReleaseDeviceResources() noexcept
        {
            if (d2dContext)
                d2dContext->SetTarget(nullptr);
            white.Reset();
            target.Reset();
            atlasSRV.Reset();
            atlas.Reset();
            d2dContext.Reset();
            d2dDevice.Reset();
            glyphs.clear();
            layouts.clear();
            shelves.clear();
            drawing = false;
        }

        bool CreateDeviceResources(Renderer& r)
        {
            ReleaseDeviceResources();
            ID3D11Device1* device = r.GetDevice();
            if (!device || !d2dFactory)
            {
                LOG_ERROR("FontManager: no D3D11 device or Direct2D factory");
                return false;
            }

            ComPtr<IDXGIDevice> dxgiDevice;
            HRESULT hr = device->QueryInterface(IID_PPV_ARGS(&dxgiDevice));
            if (GFX_FAILED(hr, "ID3D11Device1::QueryInterface(IDXGIDevice)"))
                return false;
            hr = d2dFactory->CreateDevice(dxgiDevice.Get(), &d2dDevice);
            if (GFX_FAILED(hr, "ID2D1Factory1::CreateDevice"))
                return false;
            hr = d2dDevice->CreateDeviceContext(D2D1_DEVICE_CONTEXT_OPTIONS_NONE, &d2dContext);
            if (GFX_FAILED(hr, "ID2D1Device::CreateDeviceContext"))
            {
                ReleaseDeviceResources();
                return false;
            }
            d2dContext->SetDpi(96.0f, 96.0f); // 1 DIP == 1 pixel
            d2dContext->SetUnitMode(D2D1_UNIT_MODE_PIXELS);
            d2dContext->SetAntialiasMode(D2D1_ANTIALIAS_MODE_ALIASED); // crisp white block

            D3D11_TEXTURE2D_DESC desc{};
            desc.Width = kAtlasSize;
            desc.Height = kAtlasSize;
            desc.MipLevels = 1;
            desc.ArraySize = 1;
            desc.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
            desc.SampleDesc.Count = 1;
            desc.Usage = D3D11_USAGE_DEFAULT;
            desc.BindFlags = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_RENDER_TARGET;
            hr = device->CreateTexture2D(&desc, nullptr, &atlas);
            if (GFX_FAILED(hr, "CreateTexture2D (glyph atlas)"))
            {
                ReleaseDeviceResources();
                return false;
            }
            hr = device->CreateShaderResourceView(atlas.Get(), nullptr, &atlasSRV);
            if (GFX_FAILED(hr, "CreateShaderResourceView (glyph atlas)"))
            {
                ReleaseDeviceResources();
                return false;
            }

            ComPtr<IDXGISurface> surface;
            hr = atlas.As(&surface);
            if (GFX_FAILED(hr, "ID3D11Texture2D::QueryInterface(IDXGISurface)"))
            {
                ReleaseDeviceResources();
                return false;
            }
            D2D1_BITMAP_PROPERTIES1 props{};
            props.pixelFormat.format = DXGI_FORMAT_B8G8R8A8_UNORM;
            props.pixelFormat.alphaMode = D2D1_ALPHA_MODE_PREMULTIPLIED;
            props.dpiX = 96.0f;
            props.dpiY = 96.0f;
            props.bitmapOptions = D2D1_BITMAP_OPTIONS_TARGET | D2D1_BITMAP_OPTIONS_CANNOT_DRAW;
            hr = d2dContext->CreateBitmapFromDxgiSurface(surface.Get(), &props, &target);
            if (GFX_FAILED(hr, "ID2D1DeviceContext::CreateBitmapFromDxgiSurface (glyph atlas)"))
            {
                ReleaseDeviceResources();
                return false;
            }

            const D2D1_COLOR_F whiteColor{ 1.0f, 1.0f, 1.0f, 1.0f };
            hr = d2dContext->CreateSolidColorBrush(&whiteColor, nullptr, &white);
            if (GFX_FAILED(hr, "ID2D1DeviceContext::CreateSolidColorBrush"))
            {
                ReleaseDeviceResources();
                return false;
            }
            return true;
        }

        // Clears the atlas, redraws the white block and forgets every glyph and layout.
        bool ResetAtlas()
        {
            glyphs.clear();
            layouts.clear();
            shelves.clear();
            shelves.push_back(Shelf{ 0, kWhiteBlockSize, kWhiteBlockSize + kGlyphGap });
            nextShelfY = kWhiteBlockSize + kGlyphGap;
            ++generation;

            if (!d2dContext || !target || !white)
                return false;

            d2dContext->SetTarget(target.Get());
            d2dContext->BeginDraw();
            d2dContext->Clear(D2D1_COLOR_F{ 0.0f, 0.0f, 0.0f, 0.0f });
            d2dContext->FillRectangle(D2D1_RECT_F{ 0.0f, 0.0f, static_cast<float>(kWhiteBlockSize),
                                                   static_cast<float>(kWhiteBlockSize) },
                                      white.Get());
            const HRESULT hr = d2dContext->EndDraw();
            d2dContext->SetTarget(nullptr);
            renderer.InvalidateStateCache(); // D2D used the immediate context
            return !GFX_FAILED(hr, "ID2D1DeviceContext::EndDraw (atlas reset)");
        }

        // Shelf packer: best-fitting existing shelf, else a new shelf.
        bool Allocate(int width, int height, int& outX, int& outY)
        {
            Shelf* best = nullptr;
            for (Shelf& shelf : shelves)
            {
                if (shelf.Height < height || shelf.Height > height + height / 4 + 2)
                    continue;
                if (shelf.X + width > kAtlasSize)
                    continue;
                if (!best || shelf.Height < best->Height)
                    best = &shelf;
            }
            if (!best)
            {
                if (nextShelfY + height > kAtlasSize || width > kAtlasSize)
                    return false;
                shelves.push_back(Shelf{ nextShelfY, height, 0 });
                nextShelfY += height + kGlyphGap;
                best = &shelves.back();
            }
            outX = best->X;
            outY = best->Y;
            best->X += width + kGlyphGap;
            return true;
        }

        [[nodiscard]] Rect WhiteUVRect() const noexcept
        {
            const float c = (kWhiteBlockSize * 0.5f) * kInvAtlasSize;
            return Rect{ c, c, 0.0f, 0.0f };
        }

        void EmitLine(float x, float y, float width, float thickness)
        {
            if (!(width > 0.0f))
                return;
            const float top = std::round(y);
            const float height = std::max(1.0f, std::round(thickness));
            quads.push_back(GlyphQuad{ Rect{ std::round(x), top, std::round(width), height }, WhiteUVRect() });
        }

        // Returns the atlas entry of a glyph, rasterizing it if needed; nullptr if the atlas is full.
        const GlyphEntry* EnsureGlyph(const GlyphKey& key, const DWRITE_GLYPH_RUN& run, DWRITE_MEASURING_MODE mode)
        {
            if (auto it = glyphs.find(key); it != glyphs.end())
                return &it->second;

            const bool aa = key.AntiAliased;
            d2dContext->SetTextAntialiasMode(aa ? D2D1_TEXT_ANTIALIAS_MODE_GRAYSCALE : D2D1_TEXT_ANTIALIAS_MODE_ALIASED);

            const UINT16 glyphIndex = key.Glyph;
            const FLOAT zeroAdvance = 0.0f;
            DWRITE_GLYPH_RUN single{};
            single.fontFace = run.fontFace;
            single.fontEmSize = static_cast<float>(key.EmSize64) / 64.0f;
            single.glyphCount = 1;
            single.glyphIndices = &glyphIndex;
            single.glyphAdvances = &zeroAdvance;
            single.glyphOffsets = nullptr;
            single.isSideways = run.isSideways;
            single.bidiLevel = 0;

            GlyphEntry entry;
            entry.Face = run.fontFace;

            D2D1_RECT_F bounds{};
            const HRESULT hr = d2dContext->GetGlyphRunWorldBounds(D2D1_POINT_2F{ 0.0f, 0.0f }, &single, mode, &bounds);
            if (FAILED(hr) || !(bounds.right > bounds.left) || !(bounds.bottom > bounds.top))
                return &glyphs.emplace(key, std::move(entry)).first->second; // whitespace: nothing to draw

            const float left = std::floor(bounds.left);
            const float top = std::floor(bounds.top);
            const int width = static_cast<int>(std::ceil(bounds.right) - left) + 2 * kGlyphPad;
            const int height = static_cast<int>(std::ceil(bounds.bottom) - top) + 2 * kGlyphPad;
            if (width > kAtlasSize || height > kAtlasSize)
            {
                LOG_WARNING("Glyph {} ({}x{} px) is larger than the glyph atlas; skipped", key.Glyph, width, height);
                return &glyphs.emplace(key, std::move(entry)).first->second;
            }

            int cellX = 0, cellY = 0;
            if (!Allocate(width, height, cellX, cellY))
            {
                atlasFull = true;
                return nullptr;
            }

            if (!drawing)
            {
                d2dContext->SetTarget(target.Get());
                d2dContext->BeginDraw();
                drawing = true;
            }
            const D2D1_POINT_2F origin{ static_cast<float>(cellX + kGlyphPad) - left,
                                        static_cast<float>(cellY + kGlyphPad) - top };
            d2dContext->DrawGlyphRun(origin, &single, white.Get(), mode);

            entry.OffsetX = left - kGlyphPad;
            entry.OffsetY = top - kGlyphPad;
            entry.Width = static_cast<float>(width);
            entry.Height = static_cast<float>(height);
            entry.UV = Rect{ cellX * kInvAtlasSize, cellY * kInvAtlasSize, width * kInvAtlasSize,
                             height * kInvAtlasSize };
            return &glyphs.emplace(key, std::move(entry)).first->second;
        }

        HRESULT EmitGlyphRun(float baselineX, float baselineY, DWRITE_MEASURING_MODE mode, const DWRITE_GLYPH_RUN* run)
        {
            if (!run || !run->fontFace || run->glyphCount == 0 || !run->glyphIndices || !currentFont)
                return S_OK;

            const bool rtl = (run->bidiLevel & 1u) != 0;
            GlyphKey key;
            key.Face = run->fontFace;
            key.EmSize64 = static_cast<std::uint32_t>(std::lround(std::max(0.0f, run->fontEmSize) * 64.0f));
            key.AntiAliased = currentFont->m_desc.AntiAliasing;
            if (key.EmSize64 == 0)
                return S_OK;

            float pen = baselineX;
            for (UINT32 i = 0; i < run->glyphCount; ++i)
            {
                const float advance = run->glyphAdvances ? run->glyphAdvances[i] : 0.0f;
                if (rtl)
                    pen -= advance;

                float x = pen;
                float y = baselineY;
                if (run->glyphOffsets)
                {
                    x += rtl ? -run->glyphOffsets[i].advanceOffset : run->glyphOffsets[i].advanceOffset;
                    y -= run->glyphOffsets[i].ascenderOffset;
                }
                if (!rtl)
                    pen += advance;

                key.Glyph = run->glyphIndices[i];
                const GlyphEntry* glyph = EnsureGlyph(key, *run, mode);
                if (!glyph || glyph->Width <= 0.0f)
                    continue;

                const float ox = std::round(x);
                const float oy = std::round(y);
                quads.push_back(GlyphQuad{ Rect{ ox + glyph->OffsetX, oy + glyph->OffsetY, glyph->Width, glyph->Height },
                                           glyph->UV });
            }
            return S_OK;
        }

        bool CreateLayout(const Font& font, std::string_view utf8, float maxWidth, TextAlign align,
                          ComPtr<IDWriteTextLayout>& layout, DWRITE_TEXT_METRICS& metrics)
        {
            if (!factory || !font.m_format)
                return false;
            Utf8ToWide(utf8, utf16);
            const bool wrap = maxWidth > 0.0f;
            HRESULT hr = factory->CreateTextLayout(utf16.c_str(), static_cast<UINT32>(utf16.size()), font.m_format.Get(),
                                                   wrap ? maxWidth : kHugeExtent, kHugeExtent, &layout);
            if (GFX_FAILED(hr, "IDWriteFactory::CreateTextLayout"))
                return false;
            layout->SetWordWrapping(wrap ? DWRITE_WORD_WRAPPING_WRAP : DWRITE_WORD_WRAPPING_NO_WRAP);
            layout->SetTextAlignment(wrap ? ToDWrite(align) : DWRITE_TEXT_ALIGNMENT_LEADING);
            hr = layout->GetMetrics(&metrics);
            return !GFX_FAILED(hr, "IDWriteTextLayout::GetMetrics");
        }

        static TextMetrics ToMetrics(const DWRITE_TEXT_METRICS& m, float maxWidth) noexcept
        {
            TextMetrics result;
            result.Width = maxWidth > 0.0f ? maxWidth : m.widthIncludingTrailingWhitespace;
            result.Height = m.height;
            result.LineCount = m.lineCount;
            return result;
        }

        // Draws the layout through the sink into `quads`. Returns false on a D2D/device failure.
        bool RenderLayout(IDWriteTextLayout* layout, const Font& font, float originX)
        {
            quads.clear();
            atlasFull = false;
            drawing = false;
            currentFont = &font;
            const HRESULT hr = layout->Draw(nullptr, &sink, originX, 0.0f);
            currentFont = nullptr;
            bool ok = !GFX_FAILED(hr, "IDWriteTextLayout::Draw");
            if (drawing)
            {
                const HRESULT endHr = d2dContext->EndDraw();
                d2dContext->SetTarget(nullptr);
                drawing = false;
                renderer.InvalidateStateCache(); // D2D used the immediate context
                if (endHr == D2DERR_RECREATE_TARGET)
                {
                    LOG_ERROR("Direct2D glyph rasterization failed: device lost (D2DERR_RECREATE_TARGET)");
                    return false;
                }
                if (GFX_FAILED(endHr, "ID2D1DeviceContext::EndDraw (glyphs)"))
                    ok = false;
            }
            return ok;
        }
    };

    namespace
    {
        std::uint64_t LayoutHash(std::uint32_t fontId, TextAlign align, std::uint32_t widthBits, std::string_view text)
        {
            std::uint64_t h = 1469598103934665603ull;
            h = Fnv1a(h, &fontId, sizeof(fontId));
            const auto a = static_cast<std::uint8_t>(align);
            h = Fnv1a(h, &a, 1);
            h = Fnv1a(h, &widthBits, sizeof(widthBits));
            return Fnv1a(h, text.data(), text.size());
        }

        // Non-wrapping layouts ignore alignment and width; normalize so they share one entry.
        void NormalizeLayoutParams(float& maxWidth, TextAlign& align, std::uint32_t& bits)
        {
            if (!(maxWidth > 0.0f))
            {
                maxWidth = 0.0f;
                align = TextAlign::Left;
            }
            bits = std::bit_cast<std::uint32_t>(maxWidth);
        }
    }

    // =====================================================================
    // Font
    // =====================================================================
    Font::Font() = default;
    Font::~Font() = default;

    // =====================================================================
    // FontManager
    // =====================================================================
    FontManager::FontManager(Renderer& renderer)
        : m_renderer(renderer), m_impl(std::make_unique<Impl>(renderer))
    {
    }

    FontManager::~FontManager()
    {
        if (m_impl->registered)
            m_renderer.RemoveDeviceListener(this);
        m_defaultFont = nullptr;
        m_fonts.clear();
        m_impl->ReleaseDeviceResources();
        m_impl.reset();
    }

    bool FontManager::Initialize(float dpiScale)
    {
        Impl& d = *m_impl;
        if (d.factory)
            return m_defaultFont != nullptr;

        m_dpiScale = dpiScale > 0.0f ? dpiScale : 1.0f;

        HRESULT hr = DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory5),
                                         reinterpret_cast<IUnknown**>(d.factory5.GetAddressOf()));
        if (SUCCEEDED(hr))
        {
            d.factory = d.factory5;
        }
        else
        {
            d.factory5.Reset();
            hr = DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory1),
                                     reinterpret_cast<IUnknown**>(d.factory.GetAddressOf()));
            if (GFX_FAILED(hr, "DWriteCreateFactory"))
                return false;
            LOG_WARNING("IDWriteFactory5 unavailable (Windows 10 1703+ required): custom font files are unsupported");
        }

        hr = static_cast<IDWriteFactory*>(d.factory.Get())->GetSystemFontCollection(&d.system, FALSE);
        if (GFX_FAILED(hr, "IDWriteFactory::GetSystemFontCollection"))
        {
            d.factory.Reset();
            d.factory5.Reset();
            return false;
        }

        D2D1_FACTORY_OPTIONS options{};
        options.debugLevel = D2D1_DEBUG_LEVEL_NONE;
        hr = D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, __uuidof(ID2D1Factory1), &options,
                               reinterpret_cast<void**>(d.d2dFactory.GetAddressOf()));
        if (GFX_FAILED(hr, "D2D1CreateFactory(ID2D1Factory1)"))
        {
            d.factory.Reset();
            d.factory5.Reset();
            return false;
        }

        if (!d.CreateDeviceResources(m_renderer) || !d.ResetAtlas())
        {
            LOG_ERROR("FontManager: failed to create the glyph atlas");
            d.ReleaseDeviceResources();
            d.d2dFactory.Reset();
            d.factory.Reset();
            d.factory5.Reset();
            return false;
        }

        if (!d.registered)
        {
            m_renderer.AddDeviceListener(this);
            d.registered = true;
        }

        m_defaultFont = GetFont(FontDesc{});
        if (!m_defaultFont)
        {
            LOG_ERROR("FontManager: failed to create the default font");
            return false;
        }
        return true;
    }

    bool FontManager::RebuildFormat(Font& font)
    {
        Impl& d = *m_impl;
        if (!d.factory || !d.system)
            return false;

        const FontDesc& desc = font.m_desc;
        const float pixelSize = std::max(desc.Size, 0.5f) * m_dpiScale;
        const auto weight = static_cast<DWRITE_FONT_WEIGHT>(std::clamp(desc.Weight, 1, 999));
        const DWRITE_FONT_STYLE style = desc.Italic ? DWRITE_FONT_STYLE_ITALIC : DWRITE_FONT_STYLE_NORMAL;

        std::wstring familyName = Utf8ToWide(desc.Family);
        IDWriteFontCollection* collection = nullptr; // nullptr => system collection
        ComPtr<IDWriteFontFamily> family;

        if (d.custom && FindFamily(d.custom.Get(), familyName.c_str(), family))
        {
            collection = d.custom.Get();
        }
        else if (FindFamily(d.system.Get(), familyName.c_str(), family))
        {
            collection = nullptr;
        }
        else
        {
            LOG_WARNING("Font family '{}' is not available; falling back", desc.Family);
            bool found = false;
            for (const wchar_t* candidate : { L"Segoe UI", L"Arial" })
            {
                if (FindFamily(d.system.Get(), candidate, family))
                {
                    familyName = candidate;
                    found = true;
                    break;
                }
            }
            if (!found)
            {
                if (d.system->GetFontFamilyCount() == 0 || FAILED(d.system->GetFontFamily(0, &family)))
                {
                    LOG_ERROR("No installed font families found");
                    return false;
                }
                familyName = FamilyName(family.Get());
                if (familyName.empty())
                    return false;
            }
        }

        ComPtr<IDWriteTextFormat> format;
        HRESULT hr = d.factory->CreateTextFormat(familyName.c_str(), collection, weight, style,
                                                 DWRITE_FONT_STRETCH_NORMAL, pixelSize, L"en-us", &format);
        if (GFX_FAILED(hr, "IDWriteFactory::CreateTextFormat"))
            return false;
        format->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);

        float lineHeight = pixelSize * 1.2f;
        float ascent = pixelSize * 0.9f;
        ComPtr<IDWriteFont> dwFont;
        if (SUCCEEDED(family->GetFirstMatchingFont(weight, DWRITE_FONT_STRETCH_NORMAL, style, &dwFont)))
        {
            DWRITE_FONT_METRICS fm{};
            dwFont->GetMetrics(&fm);
            if (fm.designUnitsPerEm > 0)
            {
                const float scale = pixelSize / static_cast<float>(fm.designUnitsPerEm);
                lineHeight = (static_cast<float>(fm.ascent) + fm.descent + fm.lineGap) * scale;
                ascent = static_cast<float>(fm.ascent) * scale;
            }
        }

        font.m_format = std::move(format);
        font.m_pixelSize = pixelSize;
        font.m_lineHeight = lineHeight;
        font.m_ascent = ascent;
        font.m_resolvedFamily = WideToUtf8(familyName);
        return true;
    }

    Font* FontManager::GetFont(const FontDesc& desc)
    {
        for (const auto& font : m_fonts)
        {
            if (font->m_desc == desc)
                return font.get();
        }
        if (!m_impl->factory)
        {
            LOG_ERROR("FontManager::GetFont called before Initialize");
            return m_defaultFont;
        }

        auto font = std::make_unique<Font>();
        font->m_id = m_nextFontId++;
        font->m_desc = desc;
        if (!RebuildFormat(*font))
        {
            LOG_ERROR("Failed to create font '{}' {}px", desc.Family, desc.Size);
            return m_defaultFont;
        }
        m_fonts.push_back(std::move(font));
        return m_fonts.back().get();
    }

    void FontManager::SetDefaultFont(const FontDesc& desc)
    {
        if (Font* font = GetFont(desc))
            m_defaultFont = font;
    }

    std::vector<std::string> FontManager::LoadFontFile(const std::filesystem::path& file)
    {
        Impl& d = *m_impl;
        const std::string displayPath = WideToUtf8(file.generic_wstring());
        if (!d.factory5)
        {
            LOG_ERROR("Cannot load font '{}': custom fonts require IDWriteFactory5 (Windows 10 1703+)", displayPath);
            return {};
        }

        std::error_code ec;
        if (!std::filesystem::is_regular_file(file, ec))
        {
            LOG_ERROR("Font file not found: '{}'", displayPath);
            return {};
        }
        std::filesystem::path absolute = std::filesystem::absolute(file, ec);
        if (ec)
            absolute = file;
        absolute = absolute.lexically_normal();
        const std::wstring pathKey = Utf8ToWide(ToLowerAscii(WideToUtf8(absolute.wstring())));

        for (const auto& loaded : d.loadedFiles)
        {
            if (loaded.Path == pathKey)
                return loaded.Families;
        }

        ComPtr<IDWriteFontFile> fontFile;
        HRESULT hr = d.factory5->CreateFontFileReference(absolute.c_str(), nullptr, &fontFile);
        if (GFX_FAILED(hr, "IDWriteFactory::CreateFontFileReference"))
        {
            LOG_ERROR("Failed to load font file '{}'", displayPath);
            return {};
        }
        BOOL supported = FALSE;
        DWRITE_FONT_FILE_TYPE fileType{};
        DWRITE_FONT_FACE_TYPE faceType{};
        UINT32 faceCount = 0;
        hr = fontFile->Analyze(&supported, &fileType, &faceType, &faceCount);
        if (FAILED(hr) || !supported || faceCount == 0)
        {
            LOG_ERROR("Font file '{}' is not a supported font", displayPath);
            return {};
        }

        // Families provided by this file alone.
        ComPtr<IDWriteFontSetBuilder1> singleBuilder;
        ComPtr<IDWriteFontSet> singleSet;
        ComPtr<IDWriteFontCollection1> singleCollection;
        hr = d.factory5->CreateFontSetBuilder(&singleBuilder);
        if (SUCCEEDED(hr))
            hr = singleBuilder->AddFontFile(fontFile.Get());
        if (SUCCEEDED(hr))
            hr = singleBuilder->CreateFontSet(&singleSet);
        if (SUCCEEDED(hr))
            hr = d.factory5->CreateFontCollectionFromFontSet(singleSet.Get(), &singleCollection);
        if (GFX_FAILED(hr, "Building a font collection from the font file"))
        {
            LOG_ERROR("Failed to load font file '{}'", displayPath);
            return {};
        }

        std::vector<std::string> families;
        // Through the base interface: IDWriteFontCollection1::GetFontFamily overloads hide it.
        IDWriteFontCollection* singleBase = singleCollection.Get();
        const UINT32 familyCount = singleBase->GetFontFamilyCount();
        for (UINT32 i = 0; i < familyCount; ++i)
        {
            ComPtr<IDWriteFontFamily> family;
            if (FAILED(singleBase->GetFontFamily(i, &family)))
                continue;
            const std::wstring name = FamilyName(family.Get());
            if (!name.empty())
                families.push_back(WideToUtf8(name));
        }
        if (families.empty())
        {
            LOG_ERROR("Font file '{}' contains no usable font families", displayPath);
            return {};
        }

        // Rebuild the process-wide custom collection with every loaded file.
        ComPtr<IDWriteFontSetBuilder1> builder;
        ComPtr<IDWriteFontSet> set;
        ComPtr<IDWriteFontCollection1> collection;
        hr = d.factory5->CreateFontSetBuilder(&builder);
        for (std::size_t i = 0; SUCCEEDED(hr) && i < d.customFiles.size(); ++i)
            hr = builder->AddFontFile(d.customFiles[i].Get());
        if (SUCCEEDED(hr))
            hr = builder->AddFontFile(fontFile.Get());
        if (SUCCEEDED(hr))
            hr = builder->CreateFontSet(&set);
        if (SUCCEEDED(hr))
            hr = d.factory5->CreateFontCollectionFromFontSet(set.Get(), &collection);
        if (GFX_FAILED(hr, "Rebuilding the custom font collection"))
        {
            LOG_ERROR("Failed to load font file '{}'", displayPath);
            return {};
        }

        d.custom = std::move(collection);
        d.customFiles.push_back(std::move(fontFile));
        d.loadedFiles.push_back(Impl::LoadedFile{ pathKey, families });

        std::string joined;
        for (const std::string& name : families)
        {
            if (std::find(m_customFamilies.begin(), m_customFamilies.end(), name) == m_customFamilies.end())
                m_customFamilies.push_back(name);
            if (!joined.empty())
                joined += ", ";
            joined += name;
        }
        LOG_INFO("Loaded font file '{}': {}", displayPath, joined);

        // Fonts that fell back because this family was missing now get the real one.
        bool rebuilt = false;
        for (const auto& font : m_fonts)
        {
            if (font->m_resolvedFamily == font->m_desc.Family)
                continue;
            ComPtr<IDWriteFontFamily> family;
            const std::wstring requested = Utf8ToWide(font->m_desc.Family);
            if (FindFamily(singleCollection.Get(), requested.c_str(), family))
                rebuilt = RebuildFormat(*font) || rebuilt;
        }
        if (rebuilt)
            d.layouts.clear();

        return families;
    }

    std::size_t FontManager::LoadFontDirectory(const std::filesystem::path& directory)
    {
        std::error_code ec;
        if (!std::filesystem::is_directory(directory, ec))
            return 0;

        std::size_t loaded = 0;
        std::filesystem::directory_iterator it(directory, std::filesystem::directory_options::skip_permission_denied, ec);
        for (; !ec && it != std::filesystem::directory_iterator(); it.increment(ec))
        {
            std::error_code fileEc;
            if (!it->is_regular_file(fileEc))
                continue;
            const std::string extension = ToLowerAscii(WideToUtf8(it->path().extension().wstring()));
            if (extension != ".ttf" && extension != ".otf" && extension != ".ttc")
                continue;
            if (!LoadFontFile(it->path()).empty())
                ++loaded;
        }
        return loaded;
    }

    bool FontManager::IsFamilyAvailable(std::string_view family) const
    {
        const Impl& d = *m_impl;
        const std::wstring name = Utf8ToWide(family);
        ComPtr<IDWriteFontFamily> found;
        return FindFamily(d.custom.Get(), name.c_str(), found) || FindFamily(d.system.Get(), name.c_str(), found);
    }

    void FontManager::SetDpiScale(float dpiScale)
    {
        if (!(dpiScale > 0.0f) || dpiScale == m_dpiScale)
            return;
        m_dpiScale = dpiScale;
        for (const auto& font : m_fonts)
        {
            if (!RebuildFormat(*font))
                LOG_ERROR("Failed to rebuild font '{}' for DPI scale {}", font->m_desc.Family, dpiScale);
        }
        if (m_beforeAtlasReset)
            m_beforeAtlasReset();
        m_impl->ResetAtlas();
    }

    TextMetrics FontManager::MeasureText(const Font& font, std::string_view utf8, float maxWidth)
    {
        Impl& d = *m_impl;
        TextAlign align = TextAlign::Left;
        std::uint32_t bits = 0;
        NormalizeLayoutParams(maxWidth, align, bits);
        const std::uint64_t hash = LayoutHash(font.m_id, align, bits, utf8);

        if (auto it = d.layouts.find(hash); it != d.layouts.end() && it->second.Matches(font.m_id, align, bits, utf8))
        {
            it->second.LastUsedFrame = d.frame;
            return it->second.Metrics;
        }

        ComPtr<IDWriteTextLayout> layout;
        DWRITE_TEXT_METRICS dm{};
        if (!d.CreateLayout(font, utf8, maxWidth, align, layout, dm))
            return {};
        const TextMetrics metrics = Impl::ToMetrics(dm, maxWidth);

        Impl::LayoutEntry& entry = d.layouts[hash];
        entry.Text.assign(utf8);
        entry.FontId = font.m_id;
        entry.Align = align;
        entry.MaxWidthBits = bits;
        entry.HasQuads = false;
        entry.Quads.clear();
        entry.Metrics = metrics;
        entry.LastUsedFrame = d.frame;
        entry.Generation = d.generation;
        return metrics;
    }

    std::span<const GlyphQuad> FontManager::LayoutText(const Font& font, std::string_view utf8, float maxWidth,
                                                       TextAlign align, TextMetrics* metrics)
    {
        Impl& d = *m_impl;
        if (metrics)
            *metrics = TextMetrics{};
        if (!d.factory || !d.d2dContext || !d.target || !font.m_format)
            return {};

        std::uint32_t bits = 0;
        NormalizeLayoutParams(maxWidth, align, bits);
        const std::uint64_t hash = LayoutHash(font.m_id, align, bits, utf8);

        if (auto it = d.layouts.find(hash); it != d.layouts.end())
        {
            Impl::LayoutEntry& entry = it->second;
            if (entry.HasQuads && entry.Generation == d.generation && entry.Matches(font.m_id, align, bits, utf8))
            {
                entry.LastUsedFrame = d.frame;
                if (metrics)
                    *metrics = entry.Metrics;
                return entry.Quads;
            }
        }

        ComPtr<IDWriteTextLayout> layout;
        DWRITE_TEXT_METRICS dm{};
        if (!d.CreateLayout(font, utf8, maxWidth, align, layout, dm))
            return {};
        const TextMetrics textMetrics = Impl::ToMetrics(dm, maxWidth);
        // Unwrapped text: x = 0 is the first glyph's left edge. Wrapped: the layout box's left.
        const float originX = maxWidth > 0.0f ? 0.0f : -dm.left;

        if (!d.RenderLayout(layout.Get(), font, originX))
            return {};
        if (d.atlasFull)
        {
            if (m_beforeAtlasReset)
                m_beforeAtlasReset();
            if (!d.ResetAtlas())
                return {};
            if (!d.RenderLayout(layout.Get(), font, originX))
                return {};
            if (d.atlasFull && !d.warnedAtlasFull)
            {
                LOG_WARNING("Glyph atlas ({}x{}) cannot hold all glyphs of one text layout; some glyphs are missing",
                            kAtlasSize, kAtlasSize);
                d.warnedAtlasFull = true;
            }
        }

        // Look up again: an atlas reset clears the layout cache.
        Impl::LayoutEntry& entry = d.layouts[hash];
        entry.Text.assign(utf8);
        entry.FontId = font.m_id;
        entry.Align = align;
        entry.MaxWidthBits = bits;
        entry.HasQuads = true;
        entry.Quads.assign(d.quads.begin(), d.quads.end());
        entry.Metrics = textMetrics;
        entry.LastUsedFrame = d.frame;
        entry.Generation = d.generation;
        if (metrics)
            *metrics = textMetrics;
        return entry.Quads;
    }

    ID3D11ShaderResourceView* FontManager::GetAtlasSRV() const noexcept
    {
        return m_impl->atlasSRV.Get();
    }

    Vector2 FontManager::GetWhiteUV() const noexcept
    {
        const float c = (kWhiteBlockSize * 0.5f) * kInvAtlasSize;
        return { c, c };
    }

    std::uint64_t FontManager::GetAtlasGeneration() const noexcept
    {
        return m_impl->generation;
    }

    void FontManager::NewFrame()
    {
        Impl& d = *m_impl;
        ++d.frame;
        if (d.frame % kEvictInterval != 0 || d.layouts.size() <= kEvictThreshold)
            return;
        const std::uint64_t frame = d.frame;
        std::erase_if(d.layouts, [frame](const auto& item) { return frame - item.second.LastUsedFrame > kEvictAge; });
    }

    void FontManager::OnDeviceLost()
    {
        // DirectWrite factories, collections and text formats are device-independent and stay.
        m_impl->ReleaseDeviceResources();
    }

    bool FontManager::OnDeviceRestored(Renderer& renderer)
    {
        Impl& d = *m_impl;
        if (!d.d2dFactory)
            return false;
        if (!d.CreateDeviceResources(renderer) || !d.ResetAtlas())
        {
            LOG_ERROR("FontManager: failed to restore the glyph atlas");
            return false;
        }
        return true;
    }
}
