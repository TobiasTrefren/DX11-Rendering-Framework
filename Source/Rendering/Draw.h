// Draw.h: immediate-mode 2D drawing API with automatic batching.
//
// Coordinates are pixels with (0,0) at the top-left of the render target and
// +Y down, continuous (the centre of pixel (i,j) is (i+0.5, j+0.5)). A
// 1-pixel horizontal line is crisp when drawn at y = n + 0.5. Use Dip() to
// scale DPI-independent sizes.
//
// Batching: every call appends to one CPU vertex/index stream. A new batch
// starts only when the texture, sampler or clip rectangle changes. Shapes and
// text share the glyph atlas texture, so typical UI is a handful of draw
// calls. Geometry is uploaded once per Flush() into dynamic GPU buffers that
// grow when needed and are never recreated per call.
//
// Colors are straight alpha. SetOpacity() multiplies every following call.
// Anti-aliasing comes from the renderer's MSAA target (Settings ->
// rendering.antiAliasing); text is always grayscale anti-aliased unless the
// font disables it.

#pragma once

#include "Font.h"
#include "Geometry.h"
#include "Renderer.h"
#include "Shader.h"
#include "Texture.h"

#include <span>
#include <string_view>
#include <vector>

#ifdef DrawText
#undef DrawText // <windows.h> macro; see Core/Win32.h
#endif

namespace Gfx
{
    enum class GradientDirection : std::uint8_t { Horizontal, Vertical };

    struct TextStyle
    {
        const Gfx::Font* Font = nullptr;     // nullptr = FontManager's default font
        Gfx::Color Color = Colors::White;
        TextAlign Align = TextAlign::Left;   // relative to the position (anchor)
        TextVAlign VAlign = TextVAlign::Top;
        float MaxWidth = 0.0f;               // > 0 enables word wrapping
    };

    struct DrawStatistics
    {
        std::uint32_t Batches = 0;
        std::uint32_t Flushes = 0;
        std::uint32_t Vertices = 0;
        std::uint32_t Indices = 0;
    };

    class Draw final : public IDeviceListener
    {
    public:
        Draw(Renderer& renderer, ShaderManager& shaders, TextureManager& textures, FontManager& fonts);
        ~Draw() override;
        Draw(const Draw&) = delete;
        Draw& operator=(const Draw&) = delete;

        bool Initialize();

        // ---- Frame ----------------------------------------------------------
        void BeginFrame();
        // Submits everything batched so far (call before custom 3D rendering
        // that must appear on top of, or below, later 2D drawing).
        void Flush();
        void EndFrame(); // = Flush()

        // ---- State ----------------------------------------------------------
        void SetOpacity(float opacity) noexcept;
        [[nodiscard]] float GetOpacity() const noexcept { return m_opacity; }
        // Clip rectangles nest (intersected with the parent clip).
        void PushClipRect(const Rect& rect);
        void PopClipRect();
        [[nodiscard]] Rect GetClipRect() const noexcept;
        void SetDpiScale(float scale) noexcept { m_dpiScale = scale > 0.0f ? scale : 1.0f; }
        [[nodiscard]] float GetDpiScale() const noexcept { return m_dpiScale; }
        // DIPs -> pixels.
        [[nodiscard]] float Dip(float dips) const noexcept { return dips * m_dpiScale; }
        [[nodiscard]] Vector2 GetScreenSize() const noexcept;

        // ---- Primitives -----------------------------------------------------
        void DrawLine(const Vector2& a, const Vector2& b, const Color& color, float thickness = 1.0f);
        void DrawRect(const Rect& rect, const Color& color, float thickness = 1.0f);
        void DrawFilledRect(const Rect& rect, const Color& color);
        void DrawRoundedRect(const Rect& rect, float radius, const Color& color, float thickness = 1.0f);
        void DrawFilledRoundedRect(const Rect& rect, float radius, const Color& color);
        void DrawCircle(const Vector2& center, float radius, const Color& color, float thickness = 1.0f, std::uint32_t segments = 0);
        void DrawFilledCircle(const Vector2& center, float radius, const Color& color, std::uint32_t segments = 0);
        void DrawEllipse(const Vector2& center, const Vector2& radii, const Color& color, float thickness = 1.0f, std::uint32_t segments = 0);
        void DrawFilledEllipse(const Vector2& center, const Vector2& radii, const Color& color, std::uint32_t segments = 0);
        void DrawTriangle(const Vector2& a, const Vector2& b, const Vector2& c, const Color& color, float thickness = 1.0f);
        void DrawFilledTriangle(const Vector2& a, const Vector2& b, const Vector2& c, const Color& color);
        // Closed outline.
        void DrawPolygon(std::span<const Vector2> points, const Color& color, float thickness = 1.0f);
        // Simple polygon (convex or concave, either winding).
        void DrawFilledPolygon(std::span<const Vector2> points, const Color& color);
        // Open line strip.
        void DrawPolyline(std::span<const Vector2> points, const Color& color, float thickness = 1.0f);
        // Angles in radians, clockwise on screen from +X; sweep may be negative.
        void DrawArc(const Vector2& center, float radius, float startAngle, float sweepAngle, const Color& color,
                     float thickness = 1.0f, std::uint32_t segments = 0);
        void DrawGradientRect(const Rect& rect, const Color& from, const Color& to,
                              GradientDirection direction = GradientDirection::Horizontal);
        // Per-corner colors: top-left, top-right, bottom-right, bottom-left.
        void DrawGradientRect(const Rect& rect, const Color& topLeft, const Color& topRight,
                              const Color& bottomRight, const Color& bottomLeft);

        // ---- Text (UTF-8) ---------------------------------------------------
        void DrawText(std::string_view text, const Vector2& position, const TextStyle& style = {});
        // Outline drawn as 8 offset copies of `thickness` pixels behind the fill.
        void DrawTextOutlined(std::string_view text, const Vector2& position, const TextStyle& style,
                              const Color& outlineColor, float thickness = 1.0f);
        void DrawTextShadow(std::string_view text, const Vector2& position, const TextStyle& style,
                            const Color& shadowColor, const Vector2& offset = { 2.0f, 2.0f });
        [[nodiscard]] TextMetrics MeasureText(std::string_view text, const Font* font = nullptr, float maxWidth = 0.0f);

        // ---- Images ---------------------------------------------------------
        // `source` is a pixel rectangle inside the texture (nullptr = whole texture).
        void DrawImage(const Texture& texture, const Rect& dest, float opacity = 1.0f, const Rect* source = nullptr);
        void DrawImageTinted(const Texture& texture, const Rect& dest, const Color& tint, const Rect* source = nullptr);

        [[nodiscard]] const DrawStatistics& GetStatistics() const noexcept { return m_stats; }

        void OnDeviceLost() override;
        bool OnDeviceRestored(Renderer& renderer) override;

    private:
        struct Batch
        {
            ID3D11ShaderResourceView* Texture;
            SamplerMode Sampler;
            Rect Clip;
            std::uint32_t FirstIndex;
            std::uint32_t IndexCount;
        };
        struct alignas(16) Constants
        {
            float ScreenToClip[4]; // x scale, y scale, x offset, y offset
        };

        bool CreateDeviceResources();
        void ReleaseDeviceResources();
        void UseTexture(ID3D11ShaderResourceView* srv, SamplerMode sampler);
        void CloseBatch();
        [[nodiscard]] std::uint32_t Pack(const Color& color) const noexcept;
        // False when the color is fully transparent or the clip rectangle is empty.
        [[nodiscard]] bool IsVisible(const Color& color) const noexcept;
        void UseShapeTexture();
        [[nodiscard]] const Font* ResolveFont(const Font* font) const noexcept;
        // Lays out `text`, copies its quads into m_glyphScratch and returns the
        // pixel-snapped origin for `style`. Returns false if nothing to draw.
        bool PrepareText(std::string_view text, const Vector2& position, const TextStyle& style, Vector2& origin);
        void EmitGlyphs(const Vector2& origin, std::uint32_t packedColor);
        [[nodiscard]] Vector2 AlignOffset(const TextMetrics& metrics, const TextStyle& style) const noexcept;
        void FillPathPoints(const Color& color, bool convex);
        void StrokePathPoints(const Color& color, float thickness, bool closed);

        Renderer& m_renderer;
        ShaderManager& m_shaders;
        TextureManager& m_textures;
        FontManager& m_fonts;

        const ShaderProgram* m_shader = nullptr;
        ConstantBuffer<Constants> m_constants;
        ComPtr<ID3D11Buffer> m_vertexBuffer, m_indexBuffer;
        std::uint32_t m_vertexCapacity = 0, m_indexCapacity = 0;

        MeshBuffers m_mesh;
        std::vector<Batch> m_batches;
        std::vector<Rect> m_clipStack;
        std::vector<Vector2> m_path;              // scratch for shape outlines
        std::vector<std::uint32_t> m_triScratch;  // scratch for triangulation
        std::vector<GlyphQuad> m_glyphScratch;    // copy of layout quads (outline/shadow passes)

        Vector2 m_whiteUV{};
        float m_opacity = 1.0f;
        float m_dpiScale = 1.0f;
        bool m_inFrame = false;
        DrawStatistics m_stats;
    };
}
