// Geometry.h: platform-independent 2D tessellation used by Draw.
//
// Every function appends triangles to a MeshBuffers (vertices plus 32-bit
// indices) that the caller owns and reuses between frames. Nothing here
// allocates once the buffers have grown to their working size. Kept separate
// from Draw so the tessellation can be unit-tested without a GPU.
//
// Conventions: pixel coordinates, +Y down. Triangle winding is irrelevant
// because Draw renders with culling disabled.

#pragma once

#include "../Math/Math.h"

#include <cstdint>
#include <span>
#include <vector>

namespace Gfx
{
    struct DrawVertex
    {
        Vector2 Position;     // pixels
        Vector2 UV;           // texture coordinates
        std::uint32_t Color;  // straight-alpha RGBA8 (Color::ToRGBA8Packed); premultiplied in the shader
    };
    static_assert(sizeof(DrawVertex) == 20, "DrawVertex layout must match the input layout");

    struct MeshBuffers
    {
        std::vector<DrawVertex> Vertices;
        std::vector<std::uint32_t> Indices;
        void Clear() noexcept { Vertices.clear(); Indices.clear(); }
    };

    namespace Geometry
    {
        // Segment count giving < ~0.25 px deviation from the true curve.
        [[nodiscard]] std::uint32_t SegmentsForRadius(float radius, float sweepRadians = kTwoPi) noexcept;

        // Shoelace area; positive for clockwise polygons in y-down screen space.
        [[nodiscard]] float SignedArea(std::span<const Vector2> points) noexcept;

        // Quad p0-p1-p2-p3 (in order around the perimeter) with per-corner UV and color.
        void AddQuad(MeshBuffers& mesh, const Vector2 (&p)[4], const Vector2 (&uv)[4], const std::uint32_t (&color)[4]);
        void AddFilledRect(MeshBuffers& mesh, const Rect& rect, const Vector2& uv, std::uint32_t color);
        void AddTexturedRect(MeshBuffers& mesh, const Rect& dest, const Rect& uv, std::uint32_t color);
        void AddTriangle(MeshBuffers& mesh, const Vector2& a, const Vector2& b, const Vector2& c,
                         const Vector2& uv, std::uint32_t color);

        // Thick line segment with butt caps.
        void AddLine(MeshBuffers& mesh, const Vector2& a, const Vector2& b, float thickness,
                     const Vector2& uv, std::uint32_t color);

        // Thick polyline with mitered joins; at very sharp angles the miter
        // length is clamped to 4x the half-thickness so spikes stay bounded.
        // `closed` joins the last point back to the first. Consecutive duplicate
        // points are skipped.
        void AddPolyline(MeshBuffers& mesh, std::span<const Vector2> points, bool closed, float thickness,
                         const Vector2& uv, std::uint32_t color);

        // Triangle fan; correct only for convex polygons (fast path).
        void AddConvexFill(MeshBuffers& mesh, std::span<const Vector2> points, const Vector2& uv, std::uint32_t color,
                           const Vector2* center = nullptr, std::uint32_t centerColor = 0);

        // Ear-clipping triangulation for simple (non-self-intersecting) polygons
        // of either winding, convex or concave. `scratch` is reusable working
        // memory. Returns false if the polygon is degenerate (nothing emitted).
        bool AddPolygonFill(MeshBuffers& mesh, std::span<const Vector2> points, const Vector2& uv, std::uint32_t color,
                            std::vector<std::uint32_t>& scratch);

        // Appends points on an elliptical arc. Angles are in radians, measured
        // clockwise on screen from +X (because +Y is down); `sweep` may be negative.
        // Emits segments+1 points when includeEnd, else `segments` points.
        void AppendArcPoints(std::vector<Vector2>& out, const Vector2& center, const Vector2& radii,
                             float startAngle, float sweep, std::uint32_t segments, bool includeEnd);

        // Appends the outline of a rounded rectangle (clockwise). The radius is
        // clamped to half the shorter side; radius <= 0 gives the 4 corners.
        void AppendRoundedRectPoints(std::vector<Vector2>& out, const Rect& rect, float radius);
    }
}
