// Matrix.h: 4x4 float matrix storage type with DirectXMath-backed operations.
//
// Convention (same as DirectXMath and HLSL mul(vector, matrix)):
//   row vectors, so  p' = p * M  and  (A * B) applies A first, then B.
//   A typical camera chain is  World * View * Projection.

#pragma once

#include "Vector.h"

namespace Gfx
{
    struct Matrix4x4 : DirectX::XMFLOAT4X4
    {
        // Default-constructs to identity (not zero): a safer default for transforms.
        constexpr Matrix4x4() noexcept
            : XMFLOAT4X4(1.0f, 0.0f, 0.0f, 0.0f,
                         0.0f, 1.0f, 0.0f, 0.0f,
                         0.0f, 0.0f, 1.0f, 0.0f,
                         0.0f, 0.0f, 0.0f, 1.0f) {}
        constexpr Matrix4x4(const DirectX::XMFLOAT4X4& m) noexcept : XMFLOAT4X4(m) {}
        explicit Matrix4x4(DirectX::FXMMATRIX m) noexcept { DirectX::XMStoreFloat4x4(this, m); }

        [[nodiscard]] DirectX::XMMATRIX Load() const noexcept { return DirectX::XMLoadFloat4x4(this); }

        [[nodiscard]] static constexpr Matrix4x4 Identity() noexcept { return {}; }
        [[nodiscard]] static Matrix4x4 Translation(const Vector3& t) noexcept { return Matrix4x4(DirectX::XMMatrixTranslation(t.x, t.y, t.z)); }
        [[nodiscard]] static Matrix4x4 Scaling(const Vector3& s) noexcept { return Matrix4x4(DirectX::XMMatrixScaling(s.x, s.y, s.z)); }
        [[nodiscard]] static Matrix4x4 RotationYawPitchRoll(float yaw, float pitch, float roll) noexcept
        {
            return Matrix4x4(DirectX::XMMatrixRotationRollPitchYaw(pitch, yaw, roll));
        }

        // Row-vector product: the result applies *this first, then rhs.
        [[nodiscard]] Matrix4x4 operator*(const Matrix4x4& rhs) const noexcept
        {
            return Matrix4x4(DirectX::XMMatrixMultiply(Load(), rhs.Load()));
        }

        [[nodiscard]] Matrix4x4 Transposed() const noexcept { return Matrix4x4(DirectX::XMMatrixTranspose(Load())); }

        // Returns false (and leaves `out` untouched) for singular or non-finite matrices.
        [[nodiscard]] bool TryInvert(Matrix4x4& out) const noexcept
        {
            DirectX::XMVECTOR det;
            const DirectX::XMMATRIX inv = DirectX::XMMatrixInverse(&det, Load());
            const float d = DirectX::XMVectorGetX(det);
            if (!(std::fabs(d) > 1e-12f) || !std::isfinite(d))
                return false;
            out = Matrix4x4(inv);
            return true;
        }

        [[nodiscard]] float Determinant() const noexcept { return DirectX::XMVectorGetX(DirectX::XMMatrixDeterminant(Load())); }

        // Transforms a point (w = 1) including the perspective divide.
        [[nodiscard]] Vector3 TransformPoint(const Vector3& p) const noexcept
        {
            return Vector3::Store(DirectX::XMVector3TransformCoord(p.Load(), Load()));
        }
        // Transforms a direction (w = 0), ignoring translation.
        [[nodiscard]] Vector3 TransformDirection(const Vector3& d) const noexcept
        {
            return Vector3::Store(DirectX::XMVector3TransformNormal(d.Load(), Load()));
        }
        // Full homogeneous transform of (p, 1) without the divide.
        [[nodiscard]] Vector4 TransformHomogeneous(const Vector3& p) const noexcept
        {
            return Vector4::Store(DirectX::XMVector3Transform(p.Load(), Load()));
        }
    };
}
