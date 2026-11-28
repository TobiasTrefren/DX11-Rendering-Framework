#include "Camera.h"

using namespace DirectX;

namespace Gfx
{
namespace
{
    constexpr float kMaxPitch = ToRadians(89.9f);

    [[nodiscard]] XMMATRIX Rotation(float yaw, float pitch, float roll) noexcept
    {
        // Applies roll, then pitch, then yaw.
        return XMMatrixRotationRollPitchYaw(pitch, yaw, roll);
    }
}

Camera::Camera() noexcept = default;

void Camera::SetPosition(const Vector3& position) noexcept
{
    if (!IsFinite(position) || position == m_position)
        return;
    m_position  = position;
    m_viewDirty = true;
}

void Camera::SetOrientation(float yaw, float pitch, float roll) noexcept
{
    if (!IsFinite(yaw) || !IsFinite(pitch) || !IsFinite(roll))
        return;
    m_yaw   = std::remainder(yaw, kTwoPi);
    m_pitch = Clamp(pitch, -kMaxPitch, kMaxPitch);
    m_roll  = std::remainder(roll, kTwoPi);
    m_viewDirty = true;
}

void Camera::LookAt(const Vector3& target) noexcept
{
    const Vector3 dir = target - m_position;
    if (!(dir.LengthSquared() > 1e-12f) || !IsFinite(dir))
        return;
    const Vector3 d = dir.Normalized();
    // Inverse of forward = (sin(yaw)cos(pitch), -sin(pitch), cos(yaw)cos(pitch)).
    SetOrientation(std::atan2(d.x, d.z), std::asin(Clamp(-d.y, -1.0f, 1.0f)), m_roll);
}

Vector3 Camera::GetForward() const noexcept
{
    return Vector3::Store(XMVector3TransformNormal(XMVectorSet(0, 0, 1, 0), Rotation(m_yaw, m_pitch, m_roll)));
}

Vector3 Camera::GetRight() const noexcept
{
    return Vector3::Store(XMVector3TransformNormal(XMVectorSet(1, 0, 0, 0), Rotation(m_yaw, m_pitch, m_roll)));
}

Vector3 Camera::GetUp() const noexcept
{
    return Vector3::Store(XMVector3TransformNormal(XMVectorSet(0, 1, 0, 0), Rotation(m_yaw, m_pitch, m_roll)));
}

void Camera::SetProjectionType(ProjectionType type) noexcept
{
    if (type == m_projectionType)
        return;
    m_projectionType  = type;
    m_projectionDirty = true;
}

void Camera::SetFieldOfView(float verticalDegrees) noexcept
{
    if (!IsFinite(verticalDegrees))
        return;
    m_fovDegrees      = Clamp(verticalDegrees, 1.0f, 179.0f);
    m_projectionDirty = true;
}

void Camera::SetClipPlanes(float nearZ, float farZ) noexcept
{
    if (!IsFinite(nearZ) || !IsFinite(farZ))
        return;
    m_near = std::max(nearZ, 1e-4f);
    m_far  = std::max(farZ, m_near * 1.001f + 1e-3f);
    m_projectionDirty = true;
}

void Camera::SetOrthographicHeight(float height) noexcept
{
    if (!IsFinite(height) || !(height > 0.0f))
        return;
    m_orthoHeight     = height;
    m_projectionDirty = true;
}

void Camera::SetViewport(const Viewport& viewport) noexcept
{
    if (!viewport.IsValid())
        return; // e.g. a minimized window: keep the last good projection
    m_viewport = viewport;
    const float aspect = viewport.AspectRatio();
    if (aspect != m_aspect)
    {
        m_aspect          = aspect;
        m_projectionDirty = true;
    }
}

void Camera::UpdateMatrices() const noexcept
{
    if (!m_viewDirty && !m_projectionDirty)
        return;

    if (m_viewDirty)
    {
        const XMMATRIX rot = Rotation(m_yaw, m_pitch, m_roll);
        const XMVECTOR forward = XMVector3TransformNormal(XMVectorSet(0, 0, 1, 0), rot);
        const XMVECTOR up      = XMVector3TransformNormal(XMVectorSet(0, 1, 0, 0), rot);
        m_view = Matrix4x4(XMMatrixLookToLH(m_position.Load(), forward, up));
    }
    if (m_projectionDirty)
    {
        m_projection = m_projectionType == ProjectionType::Perspective
            ? Matrix4x4(XMMatrixPerspectiveFovLH(ToRadians(m_fovDegrees), m_aspect, m_near, m_far))
            : Matrix4x4(XMMatrixOrthographicLH(m_orthoHeight * m_aspect, m_orthoHeight, m_near, m_far));
    }
    m_viewProjection  = m_view * m_projection;
    m_viewDirty       = false;
    m_projectionDirty = false;
}

const Matrix4x4& Camera::GetView() const noexcept           { UpdateMatrices(); return m_view; }
const Matrix4x4& Camera::GetProjection() const noexcept     { UpdateMatrices(); return m_projection; }
const Matrix4x4& Camera::GetViewProjection() const noexcept { UpdateMatrices(); return m_viewProjection; }

ProjectionResult Camera::Project(const Vector3& worldPos) const noexcept
{
    return WorldToScreen(worldPos, GetViewProjection(), m_viewport);
}
}
