// WorldToScreen.h: projects 3D world-space positions to 2D viewport pixels
// using a combined view-projection matrix, following Direct3D 11 conventions.
//
// Conventions (identical to DirectXMath and the D3D11 rasterizer):
//   * Row vectors, pre-multiplied:  clip = [x y z 1] * View * Projection
//     -> pass  viewProj = view * proj  (Camera::GetViewProjection() does this).
//   * Clip-space depth range is 0 <= z <= w (D3D, not OpenGL's -w..w).
//   * Screen origin is the top-left of the render target, +Y points down.
//     Results include Viewport::TopLeftX/Y.
//   * Pixel coordinates are continuous; the centre of the top-left pixel is
//     (TopLeftX + 0.5, TopLeftY + 0.5).
//
// No allocations, no exceptions, no dependencies beyond DirectXMath.

#pragma once

#include "Math.h"

#include <cstddef>
#include <cstdint>

namespace Gfx
{
    // Classification of a projected point. When more than one applies, the
    // first in this list wins.
    enum class ProjectionStatus : std::uint8_t
    {
        Invalid,        // Non-finite input/matrix result or a degenerate viewport.
        BehindCamera,   // clip.w <= epsilon: the point is at or behind the eye plane.
        OffScreen,      // In front of the camera but outside the viewport rectangle.
        DepthClipped,   // Inside the rectangle but in front of the near plane or past the far plane.
        Visible,        // Inside the rectangle and inside the depth range.
    };

    struct ProjectionResult
    {
        // Pixel position relative to the render target.
        // * Visible / OffScreen / DepthClipped: the exact projected position
        //   (outside the viewport for OffScreen, useful for edge indicators).
        // * BehindCamera: divided by |w| instead of w so the point lies on the
        //   correct side of the viewport centre. Use it only for the direction
        //   of an off-screen indicator, never as a drawing position.
        // * Invalid: (0, 0).
        Vector2 Screen{};

        // Viewport depth in [MinDepth, MaxDepth] when inside the depth range.
        float Depth = 0.0f;

        // Clip-space w; for perspective projections the view-space distance
        // along the camera's forward axis (useful for distance-based scaling).
        float ClipW = 0.0f;

        ProjectionStatus Status = ProjectionStatus::Invalid;

        [[nodiscard]] constexpr bool IsVisible() const noexcept { return Status == ProjectionStatus::Visible; }

        // In front of the camera and inside the viewport rectangle, whatever
        // its depth. This is the usual "draw a 2D overlay here?" test.
        [[nodiscard]] constexpr bool IsOnScreen() const noexcept
        {
            return Status == ProjectionStatus::Visible || Status == ProjectionStatus::DepthClipped;
        }
    };

    // Smallest clip-space w treated as "in front of the camera".
    inline constexpr float kMinClipW = 1e-6f;

    // Core SIMD entry point. Only xyz of `worldPos` are used (w is treated as 1).
    [[nodiscard]] ProjectionResult WorldToScreen(DirectX::FXMVECTOR worldPos,
                                                 DirectX::FXMMATRIX viewProj,
                                                 const Viewport& viewport) noexcept;

    [[nodiscard]] ProjectionResult WorldToScreen(const Vector3& worldPos,
                                                 const Matrix4x4& viewProj,
                                                 const Viewport& viewport) noexcept;

    // Minimal form: writes `screenOut` and returns true only when Visible.
    // On false, `screenOut` is not modified.
    [[nodiscard]] bool WorldToScreen(const Vector3& worldPos,
                                     const Matrix4x4& viewProj,
                                     const Viewport& viewport,
                                     Vector2& screenOut) noexcept;

    // Projects `count` points with the matrix and viewport constants prepared
    // once. `positions` and `results` must each hold `count` elements and must
    // not overlap. Returns the number of Visible points.
    std::size_t WorldToScreenBatch(const Vector3* positions,
                                   std::size_t count,
                                   DirectX::FXMMATRIX viewProj,
                                   const Viewport& viewport,
                                   ProjectionResult* results) noexcept;

    // Projects the segment a-b after clipping it against all six frustum planes
    // in homogeneous clip space (Liang-Barsky). This is the correct way to draw
    // 3D lines that pass behind the camera: no mirroring, no huge coordinates.
    // Returns false when no part of the segment is inside the frustum.
    [[nodiscard]] bool WorldToScreenSegment(const Vector3& a, const Vector3& b,
                                            const Matrix4x4& viewProj,
                                            const Viewport& viewport,
                                            Vector2& screenA, Vector2& screenB) noexcept;
}
