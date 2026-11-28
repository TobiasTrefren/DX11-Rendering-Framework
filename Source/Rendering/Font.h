// Font.h: DirectWrite text layout + Direct2D glyph rasterization into a GPU atlas.
//
// How text gets to the screen
//   1. DirectWrite lays out UTF-8 text (shaping, bidi, font fallback for any
//      Unicode script, word wrapping, alignment) with an IDWriteTextLayout.
//   2. A custom IDWriteTextRenderer receives positioned glyph runs. Each glyph
//      not yet in the atlas is rasterized once by Direct2D, which renders into
//      the atlas texture through DXGI surface interop on the same D3D11 device.
//      (This is why the Renderer creates the device with BGRA support.)
//   3. Draw emits one textured quad per glyph in its normal batches, so text
//      respects draw order, clipping, MSAA and opacity like any other shape.
//      The atlas also contains a white texel block used by untextured shapes,
//      so text and shapes share a batch.
//
// Sizes are in DIPs (1/96 inch) and scaled by the monitor DPI; SetDpiScale()
// rebuilds formats and the atlas. Layouts are cached per (font, text, width,
// alignment) and evicted when unused, so static text costs no layout work per frame.

#pragma once

#include "Renderer.h"

#include <filesystem>
#include <functional>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <vector>

struct IDWriteTextFormat;

namespace Gfx
{
    enum class TextAlign : std::uint8_t { Left, Center, Right };
    enum class TextVAlign : std::uint8_t { Top, Middle, Bottom };

    struct FontDesc
    {
        std::string Family = "Segoe UI";
        float Size         = 14.0f;  // DIPs
        int Weight         = 400;    // 100 (thin) .. 950 (extra black); 700 = bold
        bool Italic        = false;
        bool AntiAliasing  = true;   // grayscale AA vs aliased glyphs
        bool operator==(const FontDesc&) const = default;
    };

    struct TextMetrics
    {
        float Width = 0.0f;   // layout width in pixels (widest line)
        float Height = 0.0f;  // total height in pixels
        std::uint32_t LineCount = 0;
    };

    // One glyph: destination rectangle relative to the layout's top-left, and
    // its UV rectangle in the atlas.
    struct GlyphQuad
    {
        Rect Dest;
        Rect UV;
    };

    class Font
    {
    public:
        Font();
        ~Font();
        Font(const Font&) = delete;
        Font& operator=(const Font&) = delete;

        [[nodiscard]] const FontDesc& GetDesc() const noexcept { return m_desc; }
        // Family actually used (differs from the request if it was unavailable).
        [[nodiscard]] const std::string& GetResolvedFamily() const noexcept { return m_resolvedFamily; }
        [[nodiscard]] float GetPixelSize() const noexcept { return m_pixelSize; }
        [[nodiscard]] float GetLineHeight() const noexcept { return m_lineHeight; }
        [[nodiscard]] float GetAscent() const noexcept { return m_ascent; }
        [[nodiscard]] std::uint32_t GetId() const noexcept { return m_id; }

    private:
        friend class FontManager;
        FontDesc m_desc;
        std::string m_resolvedFamily;
        std::uint32_t m_id = 0;
        float m_pixelSize = 0.0f, m_lineHeight = 0.0f, m_ascent = 0.0f;
        ComPtr<IDWriteTextFormat> m_format;
    };

    class FontManager final : public IDeviceListener
    {
    public:
        explicit FontManager(Renderer& renderer);
        ~FontManager() override;
        FontManager(const FontManager&) = delete;
        FontManager& operator=(const FontManager&) = delete;

        bool Initialize(float dpiScale);

        // Cached; returns a stable pointer (valid until the manager is destroyed).
        // Falls back to "Segoe UI" (then any installed family) if the family is
        // missing. Never returns null after a successful Initialize().
        Font* GetFont(const FontDesc& desc);
        [[nodiscard]] Font* GetDefaultFont() const noexcept { return m_defaultFont; }
        void SetDefaultFont(const FontDesc& desc);

        // Registers a .ttf/.otf/.ttc file for this process; returns the family
        // names it provides (empty on failure). Existing Font objects keep working.
        std::vector<std::string> LoadFontFile(const std::filesystem::path& file);
        // Loads every .ttf/.otf/.ttc in a directory. Returns the number of files loaded.
        std::size_t LoadFontDirectory(const std::filesystem::path& directory);
        [[nodiscard]] bool IsFamilyAvailable(std::string_view family) const;
        [[nodiscard]] const std::vector<std::string>& GetCustomFamilies() const noexcept { return m_customFamilies; }

        void SetDpiScale(float dpiScale);
        [[nodiscard]] float GetDpiScale() const noexcept { return m_dpiScale; }

        [[nodiscard]] TextMetrics MeasureText(const Font& font, std::string_view utf8, float maxWidth = 0.0f);

        // Lays out text and makes sure all its glyphs are in the atlas. The
        // returned quads stay valid until the next LayoutText/MeasureText call
        // or atlas reset. maxWidth <= 0 means no wrapping.
        std::span<const GlyphQuad> LayoutText(const Font& font, std::string_view utf8, float maxWidth,
                                              TextAlign align, TextMetrics* metrics = nullptr);

        [[nodiscard]] ID3D11ShaderResourceView* GetAtlasSRV() const noexcept;
        // UV of the always-present white block (used by Draw for untextured geometry).
        [[nodiscard]] Vector2 GetWhiteUV() const noexcept;
        // Invoked just before the atlas is cleared because it ran out of space.
        // Draw uses it to flush quads that still reference the old contents.
        void SetBeforeAtlasResetCallback(std::function<void()> callback) { m_beforeAtlasReset = std::move(callback); }
        [[nodiscard]] std::uint64_t GetAtlasGeneration() const noexcept;

        // Once per frame: evicts layout-cache entries unused for a while.
        void NewFrame();

        void OnDeviceLost() override;
        bool OnDeviceRestored(Renderer& renderer) override;

    private:
        struct Impl;
        bool RebuildFormat(Font& font);

        Renderer& m_renderer;
        std::unique_ptr<Impl> m_impl;
        std::vector<std::unique_ptr<Font>> m_fonts;
        Font* m_defaultFont = nullptr;
        std::vector<std::string> m_customFamilies;
        float m_dpiScale = 1.0f;
        std::uint32_t m_nextFontId = 1;
        std::function<void()> m_beforeAtlasReset;
    };
}
