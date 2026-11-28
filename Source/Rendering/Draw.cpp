#include "Draw.h"

#include "../Core/Logger.h"

#include <algorithm>
#include <cmath>

namespace Gfx
{
namespace
{
    constexpr std::uint32_t kInitialVertexCapacity = 16 * 1024;
    constexpr std::uint32_t kInitialIndexCapacity  = 48 * 1024;

    [[nodiscard]] SamplerMode SamplerFor(TextureFilter filter) noexcept
    {
        switch (filter)
        {
        case TextureFilter::Point:       return SamplerMode::PointClamp;
        case TextureFilter::Anisotropic: return SamplerMode::AnisotropicClamp;
        case TextureFilter::Linear:      break;
        }
        return SamplerMode::LinearClamp;
    }
}

Draw::Draw(Renderer& renderer, ShaderManager& shaders, TextureManager& textures, FontManager& fonts)
    : m_renderer(renderer), m_shaders(shaders), m_textures(textures), m_fonts(fonts)
{
}

Draw::~Draw()
{
    m_fonts.SetBeforeAtlasResetCallback(nullptr);
    m_renderer.RemoveDeviceListener(this);
}

bool Draw::Initialize()
{
    ShaderDesc desc;
    desc.Name = "Draw2D";
    desc.File = "Draw2D.hlsl";
    desc.Layout = {
        { "POSITION", 0, DXGI_FORMAT_R32G32_FLOAT, 0 },
        { "TEXCOORD", 0, DXGI_FORMAT_R32G32_FLOAT, 8 },
        { "COLOR", 0, DXGI_FORMAT_R8G8B8A8_UNORM, 16 },
    };
    m_shader = m_shaders.Load(desc);
    if (!m_shader)
    {
        LOG_CRITICAL("Draw: the Draw2D shader is unavailable");
        return false;
    }
    if (!CreateDeviceResources())
        return false;

    m_mesh.Vertices.reserve(kInitialVertexCapacity);
    m_mesh.Indices.reserve(kInitialIndexCapacity);
    m_batches.reserve(256);
    m_clipStack.reserve(16);
    m_path.reserve(1024);
    m_glyphScratch.reserve(512);

    m_renderer.AddDeviceListener(this);
    // Quads already batched reference the atlas: submit them before it is cleared.
    m_fonts.SetBeforeAtlasResetCallback([this] { Flush(); });
    return true;
}

bool Draw::CreateDeviceResources()
{
    m_vertexCapacity = kInitialVertexCapacity;
    m_indexCapacity  = kInitialIndexCapacity;
    m_vertexBuffer = m_renderer.CreateVertexBuffer(nullptr, sizeof(DrawVertex), m_vertexCapacity, true);
    m_indexBuffer  = m_renderer.CreateIndexBuffer(nullptr, m_indexCapacity, true);
    if (!m_vertexBuffer || !m_indexBuffer || !m_constants.Create(m_renderer))
    {
        LOG_ERROR("Draw: failed to create GPU buffers");
        return false;
    }
    return true;
}

void Draw::ReleaseDeviceResources()
{
    m_vertexBuffer.Reset();
    m_indexBuffer.Reset();
    m_constants.Release();
    m_vertexCapacity = m_indexCapacity = 0;
}

void Draw::OnDeviceLost()
{
    ReleaseDeviceResources();
    m_mesh.Clear();
    m_batches.clear();
}

bool Draw::OnDeviceRestored(Renderer& /*renderer*/)
{
    return CreateDeviceResources();
}

// ---- Frame --------------------------------------------------------------------

void Draw::BeginFrame()
{
    m_mesh.Clear();
    m_batches.clear();
    m_clipStack.clear();
    m_stats = {};
    m_opacity = 1.0f;
    m_whiteUV = m_fonts.GetWhiteUV();
    m_fonts.NewFrame();
    m_inFrame = true;
}

void Draw::EndFrame()
{
    Flush();
    m_inFrame = false;
}

void Draw::CloseBatch()
{
    if (!m_batches.empty())
    {
        Batch& b = m_batches.back();
        b.IndexCount = static_cast<std::uint32_t>(m_mesh.Indices.size()) - b.FirstIndex;
    }
}

void Draw::UseTexture(ID3D11ShaderResourceView* srv, SamplerMode sampler)
{
    const Rect clip = GetClipRect();
    if (!m_batches.empty())
    {
        Batch& b = m_batches.back();
        if (b.Texture == srv && b.Sampler == sampler && b.Clip == clip)
            return;
        if (static_cast<std::uint32_t>(m_mesh.Indices.size()) == b.FirstIndex)
        {
            // The open batch is still empty: retarget it instead of adding one.
            b.Texture = srv;
            b.Sampler = sampler;
            b.Clip = clip;
            return;
        }
        CloseBatch();
    }
    m_batches.push_back({ srv, sampler, clip, static_cast<std::uint32_t>(m_mesh.Indices.size()), 0 });
}

void Draw::UseShapeTexture()
{
    // Untextured shapes sample the atlas's white block, so they batch with text.
    // Without an atlas (font system unavailable) any UV of the 1x1 white texture works.
    ID3D11ShaderResourceView* atlas = m_fonts.GetAtlasSRV();
    const TextureHandle& white = m_textures.GetWhite();
    UseTexture(atlas ? atlas : (white ? white->GetSRV() : nullptr), SamplerMode::LinearClamp);
}

void Draw::Flush()
{
    if (m_mesh.Indices.empty() || !m_inFrame || !m_shader || !m_shader->IsValid())
    {
        m_mesh.Clear();
        m_batches.clear();
        return;
    }
    CloseBatch();

    const auto vertexCount = static_cast<std::uint32_t>(m_mesh.Vertices.size());
    const auto indexCount  = static_cast<std::uint32_t>(m_mesh.Indices.size());

    // Grow the GPU buffers geometrically when a frame needs more (rare).
    if (vertexCount > m_vertexCapacity)
    {
        m_vertexCapacity = std::max(vertexCount, m_vertexCapacity * 2);
        m_vertexBuffer = m_renderer.CreateVertexBuffer(nullptr, sizeof(DrawVertex), m_vertexCapacity, true);
    }
    if (indexCount > m_indexCapacity)
    {
        m_indexCapacity = std::max(indexCount, m_indexCapacity * 2);
        m_indexBuffer = m_renderer.CreateIndexBuffer(nullptr, m_indexCapacity, true);
    }
    if (!m_vertexBuffer || !m_indexBuffer ||
        !m_renderer.UpdateBuffer(m_vertexBuffer.Get(), m_mesh.Vertices.data(), vertexCount * static_cast<std::uint32_t>(sizeof(DrawVertex))) ||
        !m_renderer.UpdateBuffer(m_indexBuffer.Get(), m_mesh.Indices.data(), indexCount * static_cast<std::uint32_t>(sizeof(std::uint32_t))))
    {
        m_mesh.Clear();
        m_batches.clear();
        return;
    }

    const float w = static_cast<float>(std::max(m_renderer.GetWidth(), 1u));
    const float h = static_cast<float>(std::max(m_renderer.GetHeight(), 1u));
    const Constants constants{ { 2.0f / w, -2.0f / h, -1.0f, 1.0f } };
    m_constants.Update(m_renderer, constants);

    m_renderer.SetViewport(m_renderer.GetFullViewport());
    m_renderer.SetShader(m_shader);
    m_renderer.SetTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    m_renderer.SetVertexBuffer(m_vertexBuffer.Get(), sizeof(DrawVertex));
    m_renderer.SetIndexBuffer(m_indexBuffer.Get(), DXGI_FORMAT_R32_UINT);
    m_renderer.SetConstantBuffer(0, m_constants.Get(), true, false);
    m_renderer.SetBlendMode(BlendMode::Premultiplied);
    m_renderer.SetDepthMode(DepthMode::Disabled);
    m_renderer.SetRasterizerMode(RasterizerMode::CullNoneScissor);

    for (const Batch& b : m_batches)
    {
        if (b.IndexCount == 0 || b.Clip.IsEmpty())
            continue;
        m_renderer.SetTexture(0, b.Texture);
        m_renderer.SetSampler(0, b.Sampler);
        m_renderer.SetScissor(b.Clip);
        m_renderer.DrawIndexed(b.IndexCount, b.FirstIndex, 0);
        ++m_stats.Batches;
    }
    ++m_stats.Flushes;
    m_stats.Vertices += vertexCount;
    m_stats.Indices += indexCount;

    m_mesh.Clear();
    m_batches.clear();
}

// ---- State ----------------------------------------------------------------------

void Draw::SetOpacity(float opacity) noexcept
{
    m_opacity = std::isfinite(opacity) ? std::clamp(opacity, 0.0f, 1.0f) : 1.0f;
}

void Draw::PushClipRect(const Rect& rect)
{
    m_clipStack.push_back(Intersection(rect, GetClipRect()));
}

void Draw::PopClipRect()
{
    if (!m_clipStack.empty())
        m_clipStack.pop_back();
}

Rect Draw::GetClipRect() const noexcept
{
    if (!m_clipStack.empty())
        return m_clipStack.back();
    const Vector2 size = GetScreenSize();
    return { 0.0f, 0.0f, size.x, size.y };
}

Vector2 Draw::GetScreenSize() const noexcept
{
    return { static_cast<float>(m_renderer.GetWidth()), static_cast<float>(m_renderer.GetHeight()) };
}

std::uint32_t Draw::Pack(const Color& color) const noexcept
{
    return color.WithOpacity(m_opacity).Clamped().ToRGBA8Packed();
}

bool Draw::IsVisible(const Color& color) const noexcept
{
    return color.a * m_opacity > 0.0f && !GetClipRect().IsEmpty();
}

void Draw::FillPathPoints(const Color& color, bool convex)
{
    const std::uint32_t c = Pack(color);
    if (convex)
    {
        Vector2 center{};
        for (const Vector2& p : m_path)
            center += p;
        center /= static_cast<float>(std::max<std::size_t>(m_path.size(), 1));
        Geometry::AddConvexFill(m_mesh, m_path, m_whiteUV, c, &center, c);
    }
    else
    {
        Geometry::AddPolygonFill(m_mesh, m_path, m_whiteUV, c, m_triScratch);
    }
}

void Draw::StrokePathPoints(const Color& color, float thickness, bool closed)
{
    Geometry::AddPolyline(m_mesh, m_path, closed, thickness, m_whiteUV, Pack(color));
}

// ---- Primitives -------------------------------------------------------------------

void Draw::DrawLine(const Vector2& a, const Vector2& b, const Color& color, float thickness)
{
    if (!IsVisible(color)) return;
    UseShapeTexture();
    Geometry::AddLine(m_mesh, a, b, thickness, m_whiteUV, Pack(color));
}

void Draw::DrawRect(const Rect& rect, const Color& color, float thickness)
{
    if (!IsVisible(color) || !(thickness > 0.0f)) return;
    UseShapeTexture();
    // The stroke is centred on the edges, built from four non-overlapping
    // bands so translucent outlines don't double-blend at the corners.
    const float h = thickness * 0.5f;
    const Rect outer = rect.Inflated(h, h);
    const Rect inner = rect.Inflated(-h, -h);
    const std::uint32_t c = Pack(color);
    if (inner.IsEmpty())
    {
        Geometry::AddFilledRect(m_mesh, outer, m_whiteUV, c);
        return;
    }
    Geometry::AddFilledRect(m_mesh, Rect::FromEdges(outer.Left(), outer.Top(), outer.Right(), inner.Top()), m_whiteUV, c);
    Geometry::AddFilledRect(m_mesh, Rect::FromEdges(outer.Left(), inner.Bottom(), outer.Right(), outer.Bottom()), m_whiteUV, c);
    Geometry::AddFilledRect(m_mesh, Rect::FromEdges(outer.Left(), inner.Top(), inner.Left(), inner.Bottom()), m_whiteUV, c);
    Geometry::AddFilledRect(m_mesh, Rect::FromEdges(inner.Right(), inner.Top(), outer.Right(), inner.Bottom()), m_whiteUV, c);
}

void Draw::DrawFilledRect(const Rect& rect, const Color& color)
{
    if (!IsVisible(color) || rect.IsEmpty()) return;
    UseShapeTexture();
    Geometry::AddFilledRect(m_mesh, rect, m_whiteUV, Pack(color));
}

void Draw::DrawRoundedRect(const Rect& rect, float radius, const Color& color, float thickness)
{
    if (!IsVisible(color) || rect.IsEmpty()) return;
    UseShapeTexture();
    m_path.clear();
    Geometry::AppendRoundedRectPoints(m_path, rect, radius);
    StrokePathPoints(color, thickness, true);
}

void Draw::DrawFilledRoundedRect(const Rect& rect, float radius, const Color& color)
{
    if (!IsVisible(color) || rect.IsEmpty()) return;
    UseShapeTexture();
    m_path.clear();
    Geometry::AppendRoundedRectPoints(m_path, rect, radius);
    FillPathPoints(color, true);
}

void Draw::DrawCircle(const Vector2& center, float radius, const Color& color, float thickness, std::uint32_t segments)
{
    DrawEllipse(center, { radius, radius }, color, thickness, segments);
}

void Draw::DrawFilledCircle(const Vector2& center, float radius, const Color& color, std::uint32_t segments)
{
    DrawFilledEllipse(center, { radius, radius }, color, segments);
}

void Draw::DrawEllipse(const Vector2& center, const Vector2& radii, const Color& color, float thickness,
                       std::uint32_t segments)
{
    if (!IsVisible(color) || !(radii.x > 0.0f) || !(radii.y > 0.0f)) return;
    UseShapeTexture();
    m_path.clear();
    const std::uint32_t seg = segments ? segments : Geometry::SegmentsForRadius(std::max(radii.x, radii.y));
    Geometry::AppendArcPoints(m_path, center, radii, 0.0f, kTwoPi, seg, false);
    StrokePathPoints(color, thickness, true);
}

void Draw::DrawFilledEllipse(const Vector2& center, const Vector2& radii, const Color& color, std::uint32_t segments)
{
    if (!IsVisible(color) || !(radii.x > 0.0f) || !(radii.y > 0.0f)) return;
    UseShapeTexture();
    m_path.clear();
    const std::uint32_t seg = segments ? segments : Geometry::SegmentsForRadius(std::max(radii.x, radii.y));
    Geometry::AppendArcPoints(m_path, center, radii, 0.0f, kTwoPi, seg, false);
    const std::uint32_t c = Pack(color);
    Geometry::AddConvexFill(m_mesh, m_path, m_whiteUV, c, &center, c);
}

void Draw::DrawTriangle(const Vector2& a, const Vector2& b, const Vector2& c, const Color& color, float thickness)
{
    if (!IsVisible(color)) return;
    UseShapeTexture();
    m_path.assign({ a, b, c });
    StrokePathPoints(color, thickness, true);
}

void Draw::DrawFilledTriangle(const Vector2& a, const Vector2& b, const Vector2& c, const Color& color)
{
    if (!IsVisible(color)) return;
    UseShapeTexture();
    Geometry::AddTriangle(m_mesh, a, b, c, m_whiteUV, Pack(color));
}

void Draw::DrawPolygon(std::span<const Vector2> points, const Color& color, float thickness)
{
    if (!IsVisible(color) || points.size() < 2) return;
    UseShapeTexture();
    Geometry::AddPolyline(m_mesh, points, true, thickness, m_whiteUV, Pack(color));
}

void Draw::DrawFilledPolygon(std::span<const Vector2> points, const Color& color)
{
    if (!IsVisible(color) || points.size() < 3) return;
    UseShapeTexture();
    Geometry::AddPolygonFill(m_mesh, points, m_whiteUV, Pack(color), m_triScratch);
}

void Draw::DrawPolyline(std::span<const Vector2> points, const Color& color, float thickness)
{
    if (!IsVisible(color) || points.size() < 2) return;
    UseShapeTexture();
    Geometry::AddPolyline(m_mesh, points, false, thickness, m_whiteUV, Pack(color));
}

void Draw::DrawArc(const Vector2& center, float radius, float startAngle, float sweepAngle, const Color& color,
                   float thickness, std::uint32_t segments)
{
    if (!IsVisible(color) || !(radius > 0.0f) || sweepAngle == 0.0f) return;
    UseShapeTexture();
    m_path.clear();
    const std::uint32_t seg = segments ? segments : Geometry::SegmentsForRadius(radius, sweepAngle);
    Geometry::AppendArcPoints(m_path, center, { radius, radius }, startAngle, sweepAngle, seg, true);
    StrokePathPoints(color, thickness, false);
}

void Draw::DrawGradientRect(const Rect& rect, const Color& from, const Color& to, GradientDirection direction)
{
    if (direction == GradientDirection::Horizontal)
        DrawGradientRect(rect, from, to, to, from);
    else
        DrawGradientRect(rect, from, from, to, to);
}

void Draw::DrawGradientRect(const Rect& rect, const Color& topLeft, const Color& topRight, const Color& bottomRight,
                            const Color& bottomLeft)
{
    if (rect.IsEmpty() || GetClipRect().IsEmpty() || m_opacity <= 0.0f) return;
    UseShapeTexture();
    const Vector2 uv = m_whiteUV;
    Geometry::AddQuad(m_mesh,
                      { { rect.Left(), rect.Top() }, { rect.Right(), rect.Top() }, { rect.Right(), rect.Bottom() }, { rect.Left(), rect.Bottom() } },
                      { uv, uv, uv, uv }, { Pack(topLeft), Pack(topRight), Pack(bottomRight), Pack(bottomLeft) });
}

// ---- Text ---------------------------------------------------------------------------

const Font* Draw::ResolveFont(const Font* font) const noexcept
{
    return font ? font : m_fonts.GetDefaultFont();
}

Vector2 Draw::AlignOffset(const TextMetrics& metrics, const TextStyle& style) const noexcept
{
    const float boxWidth = style.MaxWidth > 0.0f ? style.MaxWidth : metrics.Width;
    Vector2 offset{};
    if (style.Align == TextAlign::Center)      offset.x = -0.5f * boxWidth;
    else if (style.Align == TextAlign::Right)  offset.x = -boxWidth;
    if (style.VAlign == TextVAlign::Middle)      offset.y = -0.5f * metrics.Height;
    else if (style.VAlign == TextVAlign::Bottom) offset.y = -metrics.Height;
    return offset;
}

bool Draw::PrepareText(std::string_view text, const Vector2& position, const TextStyle& style, Vector2& origin)
{
    const Font* font = ResolveFont(style.Font);
    if (!font || text.empty() || GetClipRect().IsEmpty())
        return false;

    TextMetrics metrics;
    const std::span<const GlyphQuad> quads = m_fonts.LayoutText(*font, text, style.MaxWidth, style.Align, &metrics);
    if (quads.empty())
        return false;
    // Copy: the span is only valid until the next layout call.
    m_glyphScratch.assign(quads.begin(), quads.end());

    const Vector2 o = position + AlignOffset(metrics, style);
    // Glyphs are rasterized at whole-pixel pen positions: snap to keep them crisp.
    origin = { std::round(o.x), std::round(o.y) };
    // Bind the atlas after layout (layout may have reset it and flushed).
    UseTexture(m_fonts.GetAtlasSRV(), SamplerMode::LinearClamp);
    return true;
}

void Draw::EmitGlyphs(const Vector2& origin, std::uint32_t packedColor)
{
    for (const GlyphQuad& q : m_glyphScratch)
        Geometry::AddTexturedRect(m_mesh, { origin.x + q.Dest.X, origin.y + q.Dest.Y, q.Dest.Width, q.Dest.Height }, q.UV,
                                  packedColor);
}

void Draw::DrawText(std::string_view text, const Vector2& position, const TextStyle& style)
{
    Vector2 origin;
    if (!IsVisible(style.Color) || !PrepareText(text, position, style, origin))
        return;
    EmitGlyphs(origin, Pack(style.Color));
}

void Draw::DrawTextOutlined(std::string_view text, const Vector2& position, const TextStyle& style,
                            const Color& outlineColor, float thickness)
{
    Vector2 origin;
    if (!PrepareText(text, position, style, origin))
        return;
    if (IsVisible(outlineColor) && thickness > 0.0f)
    {
        const float t = std::max(1.0f, std::round(thickness));
        const float d = std::round(t * 0.70710678f); // diagonal offsets keep the outline round
        const Vector2 offsets[8] = { { -t, 0 }, { t, 0 }, { 0, -t }, { 0, t }, { -d, -d }, { d, -d }, { -d, d }, { d, d } };
        const std::uint32_t oc = Pack(outlineColor);
        for (const Vector2& off : offsets)
            EmitGlyphs(origin + off, oc);
    }
    if (IsVisible(style.Color))
        EmitGlyphs(origin, Pack(style.Color));
}

void Draw::DrawTextShadow(std::string_view text, const Vector2& position, const TextStyle& style,
                          const Color& shadowColor, const Vector2& offset)
{
    Vector2 origin;
    if (!PrepareText(text, position, style, origin))
        return;
    if (IsVisible(shadowColor))
        EmitGlyphs(origin + Vector2{ std::round(offset.x), std::round(offset.y) }, Pack(shadowColor));
    if (IsVisible(style.Color))
        EmitGlyphs(origin, Pack(style.Color));
}

TextMetrics Draw::MeasureText(std::string_view text, const Font* font, float maxWidth)
{
    const Font* f = ResolveFont(font);
    return f ? m_fonts.MeasureText(*f, text, maxWidth) : TextMetrics{};
}

// ---- Images ---------------------------------------------------------------------------

void Draw::DrawImage(const Texture& texture, const Rect& dest, float opacity, const Rect* source)
{
    DrawImageTinted(texture, dest, Colors::White.WithOpacity(opacity), source);
}

void Draw::DrawImageTinted(const Texture& texture, const Rect& dest, const Color& tint, const Rect* source)
{
    ID3D11ShaderResourceView* srv = texture.GetSRV();
    if (!srv || dest.IsEmpty() || !IsVisible(tint) || texture.GetWidth() == 0 || texture.GetHeight() == 0)
        return;
    const float tw = static_cast<float>(texture.GetWidth());
    const float th = static_cast<float>(texture.GetHeight());
    const Rect uv = source ? Rect{ source->X / tw, source->Y / th, source->Width / tw, source->Height / th }
                           : Rect{ 0.0f, 0.0f, 1.0f, 1.0f };
    UseTexture(srv, SamplerFor(texture.GetFilter()));
    Geometry::AddTexturedRect(m_mesh, dest, uv, Pack(tint));
}
}
