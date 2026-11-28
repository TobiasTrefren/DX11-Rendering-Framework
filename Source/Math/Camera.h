// Camera.h: application-controlled 3D camera (left-handed, DirectX conventions).
//
// Orientation is stored as yaw/pitch/roll in radians:
//   yaw   rotates about +Y (positive turns right),
//   pitch rotates about +X (positive looks down),
//   roll  rotates about the forward axis.
// Matrices are rebuilt lazily when something changed, so the getters are cheap.
// Call SetViewport() whenever the render viewport changes. It updates the
// aspect ratio and thus the projection.

#pragma once

#include "Math.h"
#include "WorldToScreen.h"

#include <cstdint>

namespace Gfx
{
    enum class ProjectionType : std::uint8_t { Perspective, Orthographic };

    class Camera
    {
    public:
        Camera() noexcept;

        // ---- Placement --------------------------------------------------
        void SetPosition(const Vector3& position) noexcept;
        [[nodiscard]] const Vector3& GetPosition() const noexcept { return m_position; }

        // Radians. Pitch is clamped to just under +/-90 degrees to avoid gimbal flip.
        void SetOrientation(float yaw, float pitch, float roll = 0.0f) noexcept;
        [[nodiscard]] float GetYaw() const noexcept { return m_yaw; }
        [[nodiscard]] float GetPitch() const noexcept { return m_pitch; }
        [[nodiscard]] float GetRoll() const noexcept { return m_roll; }

        // Points the camera at `target` (keeps the current roll). No-op if target == position.
        void LookAt(const Vector3& target) noexcept;

        [[nodiscard]] Vector3 GetForward() const noexcept;
        [[nodiscard]] Vector3 GetRight() const noexcept;
        [[nodiscard]] Vector3 GetUp() const noexcept;

        // ---- Projection -------------------------------------------------
        void SetProjectionType(ProjectionType type) noexcept;
        [[nodiscard]] ProjectionType GetProjectionType() const noexcept { return m_projectionType; }

        // Vertical field of view in degrees, clamped to [1, 179].
        void SetFieldOfView(float verticalDegrees) noexcept;
        [[nodiscard]] float GetFieldOfView() const noexcept { return m_fovDegrees; }

        // near > 0 and far > near are enforced (invalid values are corrected).
        void SetClipPlanes(float nearZ, float farZ) noexcept;
        [[nodiscard]] float GetNearPlane() const noexcept { return m_near; }
        [[nodiscard]] float GetFarPlane() const noexcept { return m_far; }

        // Height of the orthographic view volume in world units.
        void SetOrthographicHeight(float height) noexcept;
        [[nodiscard]] float GetOrthographicHeight() const noexcept { return m_orthoHeight; }

        // Updates the aspect ratio (and the viewport used by Project()).
        void SetViewport(const Viewport& viewport) noexcept;
        [[nodiscard]] const Viewport& GetViewport() const noexcept { return m_viewport; }
        [[nodiscard]] float GetAspectRatio() const noexcept { return m_aspect; }

        // ---- Matrices (row-vector convention, viewProj = view * proj) ---
        [[nodiscard]] const Matrix4x4& GetView() const noexcept;
        [[nodiscard]] const Matrix4x4& GetProjection() const noexcept;
        [[nodiscard]] const Matrix4x4& GetViewProjection() const noexcept;

        // Projects a world point through this camera into its viewport.
        [[nodiscard]] ProjectionResult Project(const Vector3& worldPos) const noexcept;

    private:
        void UpdateMatrices() const noexcept;

        Vector3 m_position{ 0.0f, 0.0f, -10.0f };
        float m_yaw = 0.0f, m_pitch = 0.0f, m_roll = 0.0f;

        ProjectionType m_projectionType = ProjectionType::Perspective;
        float m_fovDegrees  = 60.0f;
        float m_near        = 0.1f;
        float m_far         = 1000.0f;
        float m_orthoHeight = 20.0f;
        float m_aspect      = 16.0f / 9.0f;
        Viewport m_viewport{ 0.0f, 0.0f, 1920.0f, 1080.0f, 0.0f, 1.0f };

        mutable Matrix4x4 m_view, m_projection, m_viewProjection;
        mutable bool m_viewDirty = true, m_projectionDirty = true;
    };
}
