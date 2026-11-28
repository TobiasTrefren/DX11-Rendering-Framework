// MathTests.cpp: Vector/Matrix/Math helpers, Camera, Animation and Timer.

#include "TestFramework.h"

#include "../Math/Camera.h"
#include "../Math/Math.h"
#include "../Utilities/Animation.h"
#include "../Utilities/Timer.h"

#include <chrono>
#include <limits>
#include <thread>

using namespace Gfx;

namespace
{
    constexpr float kNaN = std::numeric_limits<float>::quiet_NaN();
    constexpr float kInf = std::numeric_limits<float>::infinity();

    Matrix4x4 MakeMatrix(float a00, float a01, float a02, float a03,
                         float a10, float a11, float a12, float a13,
                         float a20, float a21, float a22, float a23,
                         float a30, float a31, float a32, float a33)
    {
        return Matrix4x4(DirectX::XMFLOAT4X4(a00, a01, a02, a03, a10, a11, a12, a13,
                                             a20, a21, a22, a23, a30, a31, a32, a33));
    }

    bool Near3(const Vector3& a, const Vector3& b, float eps = 1e-4f)
    {
        return std::fabs(a.x - b.x) <= eps && std::fabs(a.y - b.y) <= eps && std::fabs(a.z - b.z) <= eps;
    }

    constexpr Easing::Type kAllEasings[] = {
        Easing::Type::Linear,       Easing::Type::SmoothStep,     Easing::Type::EaseIn,
        Easing::Type::EaseOut,      Easing::Type::EaseInOut,      Easing::Type::EaseInCubic,
        Easing::Type::EaseOutCubic, Easing::Type::EaseInOutCubic, Easing::Type::EaseOutBack,
        Easing::Type::EaseOutElastic, Easing::Type::EaseOutBounce,
    };
}

// ============================================================================
// Vectors
// ============================================================================

TEST_CASE("Math: Vector2 arithmetic")
{
    const Vector2 a{ 1.0f, 2.0f }, b{ 3.0f, -4.0f };
    CHECK((a + b) == Vector2(4.0f, -2.0f));
    CHECK((a - b) == Vector2(-2.0f, 6.0f));
    CHECK((a * b) == Vector2(3.0f, -8.0f));
    CHECK((a * 2.0f) == Vector2(2.0f, 4.0f));
    CHECK((2.0f * a) == Vector2(2.0f, 4.0f));
    CHECK((b / 2.0f) == Vector2(1.5f, -2.0f));
    CHECK(-a == Vector2(-1.0f, -2.0f));
    Vector2 c = a;
    c += b;
    CHECK(c == Vector2(4.0f, -2.0f));
    c *= 0.5f;
    CHECK(c == Vector2(2.0f, -1.0f));
    CHECK(Vector2(3.0f) == Vector2(3.0f, 3.0f));
    CHECK_NEAR(b.Length(), 5.0f, 1e-6f);
    CHECK_NEAR(b.LengthSquared(), 25.0f, 1e-6f);
    CHECK(Vector2(1.0f, 0.0f).Perpendicular() == Vector2(-0.0f, 1.0f));
}

TEST_CASE("Math: Vector3/Vector4 arithmetic")
{
    const Vector3 a{ 1.0f, 2.0f, 3.0f }, b{ 4.0f, 5.0f, 6.0f };
    CHECK((a + b) == Vector3(5.0f, 7.0f, 9.0f));
    CHECK((b - a) == Vector3(3.0f, 3.0f, 3.0f));
    CHECK((a * 2.0f) == Vector3(2.0f, 4.0f, 6.0f));
    CHECK_NEAR(Vector3(2.0f, 3.0f, 6.0f).Length(), 7.0f, 1e-6f);

    const Vector4 v{ a, 1.0f };
    CHECK(v == Vector4(1.0f, 2.0f, 3.0f, 1.0f));
    CHECK(v.XYZ() == a);
    CHECK_NEAR(Vector4(1.0f, 1.0f, 1.0f, 1.0f).Length(), 2.0f, 1e-6f);
}

TEST_CASE("Math: Normalized, including the zero vector")
{
    const Vector2 n2 = Vector2(3.0f, 4.0f).Normalized();
    CHECK_NEAR(n2.x, 0.6f, 1e-6f);
    CHECK_NEAR(n2.y, 0.8f, 1e-6f);
    const Vector3 n3 = Vector3(0.0f, 0.0f, -5.0f).Normalized();
    CHECK(Near3(n3, { 0.0f, 0.0f, -1.0f }, 1e-6f));
    CHECK_NEAR(Vector4(1.0f, 2.0f, 3.0f, 4.0f).Normalized().Length(), 1.0f, 1e-5f);

    // Zero length gives the zero vector, never NaN.
    CHECK(Vector2().Normalized() == Vector2());
    CHECK(Vector3().Normalized() == Vector3());
    CHECK(Vector4().Normalized() == Vector4());
    CHECK(IsFinite(Vector3().Normalized()));
}

TEST_CASE("Math: Dot, Cross, Distance, Lerp")
{
    CHECK_NEAR(Dot(Vector2(1.0f, 2.0f), Vector2(3.0f, 4.0f)), 11.0f, 1e-6f);
    CHECK_NEAR(Dot(Vector3(1.0f, 2.0f, 3.0f), Vector3(4.0f, -5.0f, 6.0f)), 12.0f, 1e-6f);
    CHECK_NEAR(Dot(Vector4(1, 1, 1, 1), Vector4(1, 2, 3, 4)), 10.0f, 1e-6f);

    // 2D cross: positive when b is counter-clockwise from a (y-up).
    CHECK_NEAR(Cross(Vector2(1.0f, 0.0f), Vector2(0.0f, 1.0f)), 1.0f, 1e-6f);
    CHECK_NEAR(Cross(Vector2(0.0f, 1.0f), Vector2(1.0f, 0.0f)), -1.0f, 1e-6f);
    CHECK_NEAR(Cross(Vector2(2.0f, 2.0f), Vector2(1.0f, 1.0f)), 0.0f, 1e-6f);

    CHECK(Near3(Cross(Vector3(1, 0, 0), Vector3(0, 1, 0)), { 0, 0, 1 }, 1e-6f));
    CHECK(Near3(Cross(Vector3(0, 1, 0), Vector3(1, 0, 0)), { 0, 0, -1 }, 1e-6f));
    const Vector3 a{ 1.0f, 2.0f, 3.0f }, b{ -2.0f, 0.5f, 4.0f };
    const Vector3 c = Cross(a, b);
    CHECK_NEAR(Dot(c, a), 0.0f, 1e-5f);
    CHECK_NEAR(Dot(c, b), 0.0f, 1e-5f);

    CHECK_NEAR(Distance(Vector2(1.0f, 1.0f), Vector2(4.0f, 5.0f)), 5.0f, 1e-6f);
    CHECK_NEAR(Distance(Vector3(1, 2, 3), Vector3(1, 2, 3)), 0.0f, 1e-6f);
    CHECK_NEAR(DistanceSquared(Vector3(0, 0, 0), Vector3(1, 2, 2)), 9.0f, 1e-6f);

    CHECK(Lerp(Vector2(0.0f, 10.0f), Vector2(10.0f, 20.0f), 0.5f) == Vector2(5.0f, 15.0f));
    CHECK(Lerp(Vector3(1, 1, 1), Vector3(3, 3, 3), 0.0f) == Vector3(1, 1, 1));
    CHECK(Lerp(Vector3(1, 1, 1), Vector3(3, 3, 3), 1.0f) == Vector3(3, 3, 3));
    CHECK_NEAR(Lerp(2.0f, 4.0f, 0.25f), 2.5f, 1e-6f);
    CHECK(Min(Vector2(1, 5), Vector2(3, 2)) == Vector2(1, 2));
    CHECK(Max(Vector2(1, 5), Vector2(3, 2)) == Vector2(3, 5));
}

// ============================================================================
// Scalar helpers
// ============================================================================

TEST_CASE("Math: Clamp, Saturate, SmoothStep, InverseLerp, Remap")
{
    CHECK(Clamp(5, 0, 3) == 3);
    CHECK(Clamp(-2, 0, 3) == 0);
    CHECK(Clamp(2, 0, 3) == 2);
    CHECK_NEAR(Clamp(0.5f, 0.0f, 1.0f), 0.5f, 0.0f);
    CHECK_NEAR(Saturate(-0.5f), 0.0f, 0.0f);
    CHECK_NEAR(Saturate(1.5f), 1.0f, 0.0f);
    CHECK_NEAR(Saturate(0.25f), 0.25f, 0.0f);

    CHECK_NEAR(SmoothStep(0.0f, 1.0f, -1.0f), 0.0f, 1e-6f);
    CHECK_NEAR(SmoothStep(0.0f, 1.0f, 2.0f), 1.0f, 1e-6f);
    CHECK_NEAR(SmoothStep(0.0f, 1.0f, 0.5f), 0.5f, 1e-6f);
    CHECK_NEAR(SmoothStep(0.0f, 1.0f, 0.25f), 0.15625f, 1e-6f);
    CHECK_NEAR(SmoothStep(10.0f, 20.0f, 15.0f), 0.5f, 1e-6f);

    CHECK_NEAR(InverseLerp(10.0f, 20.0f, 15.0f), 0.5f, 1e-6f);
    CHECK_NEAR(InverseLerp(10.0f, 20.0f, 30.0f), 2.0f, 1e-6f); // not clamped
    CHECK_NEAR(InverseLerp(5.0f, 5.0f, 7.0f), 0.0f, 0.0f);     // a == b
    CHECK_NEAR(Remap(5.0f, 0.0f, 10.0f, 100.0f, 200.0f), 150.0f, 1e-4f);
    CHECK_NEAR(Remap(0.0f, -1.0f, 1.0f, 0.0f, 1.0f), 0.5f, 1e-6f);
    CHECK_NEAR(Remap(3.0f, 3.0f, 3.0f, 7.0f, 9.0f), 7.0f, 1e-6f);
}

TEST_CASE("Math: ToRadians / ToDegrees")
{
    CHECK_NEAR(ToRadians(180.0f), kPi, 1e-6f);
    CHECK_NEAR(ToRadians(90.0f), kHalfPi, 1e-6f);
    CHECK_NEAR(ToDegrees(kPi), 180.0f, 1e-4f);
    CHECK_NEAR(ToDegrees(ToRadians(37.5f)), 37.5f, 1e-4f);
    CHECK_NEAR(ToRadians(0.0f), 0.0f, 0.0f);
}

TEST_CASE("Math: IsFinite for scalars, vectors and matrices")
{
    CHECK(IsFinite(1.0f));
    CHECK(!IsFinite(kNaN));
    CHECK(!IsFinite(kInf));
    CHECK(!IsFinite(-kInf));
    CHECK(IsFinite(Vector2(1.0f, 2.0f)));
    CHECK(!IsFinite(Vector2(kNaN, 0.0f)));
    CHECK(!IsFinite(Vector2(0.0f, kInf)));
    CHECK(IsFinite(Vector3(1.0f, 2.0f, 3.0f)));
    CHECK(!IsFinite(Vector3(0.0f, 0.0f, kNaN)));
    CHECK(IsFinite(Vector4(1, 2, 3, 4)));
    CHECK(!IsFinite(Vector4(0, 0, 0, -kInf)));

    Matrix4x4 m;
    CHECK(IsFinite(m));
    m._43 = kNaN;
    CHECK(!IsFinite(m));
    Matrix4x4 m2;
    m2._11 = kInf;
    CHECK(!IsFinite(m2));
}

TEST_CASE("Math: NearlyEqual")
{
    // Absolute tolerance near zero.
    CHECK(NearlyEqual(0.0f, 0.0f));
    CHECK(NearlyEqual(0.0f, 5e-7f));
    CHECK(NearlyEqual(1e-7f, -1e-7f));
    CHECK(!NearlyEqual(0.0f, 1e-3f));
    CHECK(NearlyEqual(0.0f, -0.0f));
    // Relative tolerance for large values.
    CHECK(NearlyEqual(1.0e6f, 1.0e6f + 1.0f));      // 1e-6 relative
    CHECK(!NearlyEqual(1.0e6f, 1.0e6f + 100.0f));   // 1e-4 relative
    CHECK(NearlyEqual(1.0e20f, 1.0000001e20f));
    CHECK(!NearlyEqual(1.0f, 1.001f));
    CHECK(!NearlyEqual(1.0f, -1.0f));
    // NaN never equal, not even to itself.
    CHECK(!NearlyEqual(kNaN, kNaN));
    CHECK(!NearlyEqual(kNaN, 0.0f));
    CHECK(!NearlyEqual(0.0f, kNaN));
    // Infinities: equal only to the same infinity.
    CHECK(NearlyEqual(kInf, kInf));
    CHECK(NearlyEqual(-kInf, -kInf));
    CHECK(!NearlyEqual(kInf, -kInf));
    CHECK(!NearlyEqual(kInf, 1.0e30f));
    CHECK(!NearlyEqual(std::numeric_limits<float>::max(), kInf));
    // Custom tolerances.
    CHECK(NearlyEqual(1.0f, 1.05f, 0.1f, 0.0f));
    CHECK(!NearlyEqual(1.0f, 1.05f, 0.01f, 0.0f));

    // Vectors and matrices.
    CHECK(NearlyEqual(Vector2(1.0f, 2.0f), Vector2(1.0f, 2.0f + 1e-7f)));
    CHECK(!NearlyEqual(Vector2(1.0f, 2.0f), Vector2(1.0f, 2.1f)));
    CHECK(NearlyEqual(Vector3(1, 2, 3), Vector3(1, 2, 3)));
    CHECK(!NearlyEqual(Vector3(1, 2, 3), Vector3(1, 2, kNaN)));
    Matrix4x4 m;
    CHECK(NearlyEqual(m, Matrix4x4::Identity()));
    Matrix4x4 m2;
    m2._32 = 0.01f;
    CHECK(!NearlyEqual(m, m2));
}

// ============================================================================
// Matrices
// ============================================================================

TEST_CASE("Math: Matrix default is identity")
{
    const Matrix4x4 m;
    CHECK(m._11 == 1.0f && m._22 == 1.0f && m._33 == 1.0f && m._44 == 1.0f);
    CHECK(m._12 == 0.0f && m._41 == 0.0f && m._34 == 0.0f);
    CHECK(Near3(m.TransformPoint({ 1, 2, 3 }), { 1, 2, 3 }, 0.0f));
    CHECK_NEAR(m.Determinant(), 1.0f, 1e-6f);
}

TEST_CASE("Math: Matrix multiply order (row vectors, A*B applies A first)")
{
    const Matrix4x4 T = Matrix4x4::Translation({ 10.0f, 0.0f, 0.0f });
    const Matrix4x4 S = Matrix4x4::Scaling({ 2.0f, 2.0f, 2.0f });
    const Vector3 p{ 1.0f, 1.0f, 1.0f };

    // Scale first, then translate.
    CHECK(Near3((S * T).TransformPoint(p), { 12.0f, 2.0f, 2.0f }));
    // Translate first, then scale.
    CHECK(Near3((T * S).TransformPoint(p), { 22.0f, 2.0f, 2.0f }));
    // Composition equals applying sequentially.
    CHECK(Near3((S * T).TransformPoint(p), T.TransformPoint(S.TransformPoint(p))));

    // Rotation 90 degrees yaw maps +Z to +X in a left-handed system (positive turns right).
    const Matrix4x4 R = Matrix4x4::RotationYawPitchRoll(kHalfPi, 0.0f, 0.0f);
    CHECK(Near3(R.TransformDirection({ 0, 0, 1 }), { 1, 0, 0 }));
    CHECK(Near3((R * T).TransformPoint({ 0, 0, 1 }), { 11, 0, 0 }));

    // Directions ignore translation.
    CHECK(Near3(T.TransformDirection({ 0, 1, 0 }), { 0, 1, 0 }));
    // Homogeneous w for an affine transform is 1.
    const Vector4 h = T.TransformHomogeneous({ 1, 2, 3 });
    CHECK_NEAR(h.w, 1.0f, 1e-6f);
    CHECK_NEAR(h.x, 11.0f, 1e-5f);
}

TEST_CASE("Math: Matrix Transposed")
{
    const Matrix4x4 m = MakeMatrix(1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16);
    const Matrix4x4 t = m.Transposed();
    CHECK(t._12 == 5.0f && t._21 == 2.0f);
    CHECK(t._14 == 13.0f && t._41 == 4.0f);
    CHECK(t._11 == 1.0f && t._44 == 16.0f);
    CHECK(NearlyEqual(t.Transposed(), m));
}

TEST_CASE("Math: Matrix TryInvert and Determinant")
{
    const Matrix4x4 m = Matrix4x4::Scaling({ 2.0f, 3.0f, 4.0f }) *
                        Matrix4x4::RotationYawPitchRoll(0.3f, -0.7f, 1.1f) *
                        Matrix4x4::Translation({ 5.0f, -6.0f, 7.0f });
    CHECK_NEAR(m.Determinant(), 24.0f, 1e-3f);

    Matrix4x4 inv;
    CHECK(m.TryInvert(inv));
    CHECK(NearlyEqual(m * inv, Matrix4x4::Identity()));
    CHECK(NearlyEqual(inv * m, Matrix4x4::Identity()));
    const Vector3 p{ 1.5f, -2.0f, 0.25f };
    CHECK(Near3(inv.TransformPoint(m.TransformPoint(p)), p, 1e-4f));

    // Singular: returns false and leaves `out` untouched.
    const Matrix4x4 singular = MakeMatrix(1, 2, 3, 4, 2, 4, 6, 8, 0, 0, 1, 0, 0, 0, 0, 1);
    CHECK_NEAR(singular.Determinant(), 0.0f, 1e-6f);
    Matrix4x4 sentinel = MakeMatrix(7, 7, 7, 7, 7, 7, 7, 7, 7, 7, 7, 7, 7, 7, 7, 7);
    const Matrix4x4 before = sentinel;
    CHECK(!singular.TryInvert(sentinel));
    CHECK(NearlyEqual(sentinel, before, 0.0f, 0.0f));

    const Matrix4x4 zero = Matrix4x4::Scaling({ 0.0f, 0.0f, 0.0f });
    CHECK(!zero.TryInvert(sentinel));
    CHECK(sentinel._11 == 7.0f);

    // Non-finite input.
    Matrix4x4 bad;
    bad._22 = kNaN;
    CHECK(!bad.TryInvert(sentinel));
    CHECK(sentinel._11 == 7.0f);

    // Determinant of a known matrix.
    const Matrix4x4 d = MakeMatrix(2, 0, 0, 0, 0, 3, 0, 0, 0, 0, -1, 0, 1, 2, 3, 1);
    CHECK_NEAR(d.Determinant(), -6.0f, 1e-5f);
}

// ============================================================================
// Rect / Viewport
// ============================================================================

TEST_CASE("Math: Rect basics and Contains")
{
    const Rect r{ 10.0f, 20.0f, 30.0f, 40.0f };
    CHECK(r.Left() == 10.0f && r.Top() == 20.0f && r.Right() == 40.0f && r.Bottom() == 60.0f);
    CHECK(r.Center() == Vector2(25.0f, 40.0f));
    CHECK(Rect::FromEdges(10.0f, 20.0f, 40.0f, 60.0f) == r);
    CHECK(r.Contains({ 10.0f, 20.0f }));       // top-left inclusive
    CHECK(r.Contains({ 39.9f, 59.9f }));
    CHECK(!r.Contains({ 40.0f, 30.0f }));      // right exclusive
    CHECK(!r.Contains({ 20.0f, 60.0f }));      // bottom exclusive
    CHECK(!r.Contains({ 9.9f, 30.0f }));
    const Rect inflated = r.Inflated(5.0f, 1.0f);
    CHECK(inflated == Rect(5.0f, 19.0f, 40.0f, 42.0f));
}

TEST_CASE("Math: Rect IsEmpty")
{
    CHECK(Rect{}.IsEmpty());
    CHECK(Rect(0, 0, 0, 10).IsEmpty());
    CHECK(Rect(0, 0, 10, 0).IsEmpty());
    CHECK(Rect(0, 0, -5, 10).IsEmpty());
    CHECK(Rect(0, 0, kNaN, 10).IsEmpty());
    CHECK(!Rect(0, 0, 1, 1).IsEmpty());
    // An empty rect contains nothing.
    CHECK(!Rect(0, 0, 0, 0).Contains({ 0.0f, 0.0f }));
}

TEST_CASE("Math: Rect Intersects (touching edges don't intersect)")
{
    const Rect a{ 0.0f, 0.0f, 10.0f, 10.0f };
    CHECK(a.Intersects(Rect(5, 5, 10, 10)));
    CHECK(a.Intersects(Rect(2, 2, 2, 2)));       // contained
    CHECK(!a.Intersects(Rect(10, 0, 5, 5)));     // touching right edge
    CHECK(!a.Intersects(Rect(0, 10, 5, 5)));     // touching bottom edge
    CHECK(!a.Intersects(Rect(-5, 0, 5, 5)));     // touching left edge
    CHECK(!a.Intersects(Rect(10, 10, 5, 5)));    // touching corner
    CHECK(!a.Intersects(Rect(20, 20, 5, 5)));
    CHECK(!a.Intersects(Rect(5, 5, 0, 0)));      // empty inside
    CHECK(Rect(5, 5, 10, 10).Intersects(a));     // symmetric
}

TEST_CASE("Math: Rect Intersection and Union")
{
    const Rect a{ 0.0f, 0.0f, 10.0f, 10.0f };
    const Rect b{ 5.0f, 2.0f, 10.0f, 4.0f };
    CHECK(Intersection(a, b) == Rect(5.0f, 2.0f, 5.0f, 4.0f));
    CHECK(Intersection(b, a) == Rect(5.0f, 2.0f, 5.0f, 4.0f));
    // Disjoint / touching -> empty rect at (0,0).
    const Rect none = Intersection(a, Rect(20, 20, 5, 5));
    CHECK(none.IsEmpty());
    CHECK(none.X == 0.0f && none.Y == 0.0f);
    const Rect touch = Intersection(a, Rect(10, 0, 5, 5));
    CHECK(touch.IsEmpty());
    CHECK(touch.X == 0.0f && touch.Y == 0.0f);

    CHECK(Union(a, b) == Rect(0.0f, 0.0f, 15.0f, 10.0f));
    CHECK(Union(a, Rect(20, 20, 5, 5)) == Rect(0.0f, 0.0f, 25.0f, 25.0f));
    // Empty inputs are ignored (even when they're far away).
    CHECK(Union(a, Rect(100, 100, 0, 0)) == a);
    CHECK(Union(Rect(-50, -50, 0, 3), a) == a);
    CHECK(Union(Rect{}, Rect{}).IsEmpty());
}

TEST_CASE("Math: Viewport AspectRatio / IsValid / Bounds")
{
    Viewport vp{ 0.0f, 0.0f, 1920.0f, 1080.0f, 0.0f, 1.0f };
    CHECK_NEAR(vp.AspectRatio(), 16.0f / 9.0f, 1e-6f);
    CHECK(vp.IsValid());
    vp.Height = 0.0f;
    CHECK_NEAR(vp.AspectRatio(), 1.0f, 0.0f);
    CHECK(!vp.IsValid());
    CHECK(!Viewport{}.IsValid());
    CHECK(!Viewport(0, 0, -10, 10, 0, 1).IsValid());
    CHECK(!Viewport(kNaN, 0, 10, 10, 0, 1).IsValid());
    CHECK(!Viewport(0, 0, 10, 10, 0, kInf).IsValid());
    const Viewport offset{ 100.0f, 50.0f, 200.0f, 100.0f, 0.0f, 1.0f };
    CHECK(offset.Bounds() == Rect(100.0f, 50.0f, 200.0f, 100.0f));
    CHECK(offset == offset);
}

// ============================================================================
// Camera
// ============================================================================

TEST_CASE("Camera: default looks down +Z")
{
    const Camera cam;
    CHECK(Near3(cam.GetForward(), { 0, 0, 1 }));
    CHECK(Near3(cam.GetRight(), { 1, 0, 0 }));
    CHECK(Near3(cam.GetUp(), { 0, 1, 0 }));
    CHECK(cam.GetProjectionType() == ProjectionType::Perspective);
    // A point straight ahead projects to the viewport centre.
    const ProjectionResult r = cam.Project(cam.GetPosition() + Vector3(0, 0, 10));
    CHECK(r.IsVisible());
    const Viewport& vp = cam.GetViewport();
    CHECK_NEAR(r.Screen.x, vp.TopLeftX + vp.Width * 0.5f, 1e-2f);
    CHECK_NEAR(r.Screen.y, vp.TopLeftY + vp.Height * 0.5f, 1e-2f);
    // Point behind the camera.
    CHECK(cam.Project(cam.GetPosition() - Vector3(0, 0, 10)).Status == ProjectionStatus::BehindCamera);
}

TEST_CASE("Camera: yaw/pitch directions and pitch clamping")
{
    Camera cam;
    cam.SetOrientation(kHalfPi, 0.0f);
    CHECK(Near3(cam.GetForward(), { 1, 0, 0 })); // positive yaw turns right
    cam.SetOrientation(0.0f, 0.5f);
    CHECK(cam.GetForward().y < 0.0f);            // positive pitch looks down

    cam.SetOrientation(0.0f, 3.0f);
    CHECK(cam.GetPitch() < kHalfPi);
    CHECK(cam.GetPitch() > ToRadians(80.0f));
    CHECK(IsFinite(cam.GetForward()));
    cam.SetOrientation(0.0f, -3.0f);
    CHECK(cam.GetPitch() > -kHalfPi);
    CHECK(cam.GetPitch() < -ToRadians(80.0f));
    CHECK(IsFinite(cam.GetView()));
}

TEST_CASE("Camera: LookAt points the forward vector at the target")
{
    Camera cam;
    cam.SetPosition({ 1.0f, 2.0f, 3.0f });
    const Vector3 target{ -4.0f, 0.5f, 10.0f };
    cam.LookAt(target);
    const Vector3 expected = (target - cam.GetPosition()).Normalized();
    CHECK(Near3(cam.GetForward(), expected, 1e-4f));
    CHECK_NEAR(cam.GetForward().Length(), 1.0f, 1e-5f);
    // Orthonormal basis.
    CHECK_NEAR(Dot(cam.GetForward(), cam.GetRight()), 0.0f, 1e-5f);
    CHECK_NEAR(Dot(cam.GetForward(), cam.GetUp()), 0.0f, 1e-5f);

    // LookAt(position) is a no-op.
    const Vector3 before = cam.GetForward();
    cam.LookAt(cam.GetPosition());
    CHECK(Near3(cam.GetForward(), before, 1e-6f));
}

TEST_CASE("Camera: SetViewport updates aspect and projection; invalid viewport ignored")
{
    Camera cam;
    cam.SetViewport({ 0.0f, 0.0f, 800.0f, 800.0f, 0.0f, 1.0f });
    CHECK_NEAR(cam.GetAspectRatio(), 1.0f, 1e-6f);
    const Matrix4x4 square = cam.GetProjection();
    CHECK_NEAR(square._11, square._22, 1e-5f);

    cam.SetViewport({ 0.0f, 0.0f, 1600.0f, 800.0f, 0.0f, 1.0f });
    CHECK_NEAR(cam.GetAspectRatio(), 2.0f, 1e-6f);
    const Matrix4x4 wide = cam.GetProjection();
    CHECK_NEAR(wide._11 * 2.0f, wide._22, 1e-4f);
    CHECK(!NearlyEqual(square, wide));

    // Invalid viewport: ignored.
    cam.SetViewport({ 0.0f, 0.0f, 0.0f, 600.0f, 0.0f, 1.0f });
    CHECK_NEAR(cam.GetAspectRatio(), 2.0f, 1e-6f);
    CHECK(cam.GetViewport().Width == 1600.0f);
    cam.SetViewport({ 0.0f, 0.0f, kNaN, 600.0f, 0.0f, 1.0f });
    CHECK(cam.GetViewport().Width == 1600.0f);
    CHECK(NearlyEqual(cam.GetProjection(), wide));
}

TEST_CASE("Camera: field of view clamping")
{
    Camera cam;
    cam.SetFieldOfView(0.0f);
    CHECK_NEAR(cam.GetFieldOfView(), 1.0f, 1e-6f);
    cam.SetFieldOfView(500.0f);
    CHECK_NEAR(cam.GetFieldOfView(), 179.0f, 1e-6f);
    cam.SetFieldOfView(90.0f);
    CHECK_NEAR(cam.GetFieldOfView(), 90.0f, 1e-6f);
    // Vertical FOV of 90 degrees: _22 = cot(45) = 1.
    CHECK_NEAR(cam.GetProjection()._22, 1.0f, 1e-5f);
}

TEST_CASE("Camera: SetClipPlanes corrects invalid values")
{
    Camera cam;
    cam.SetClipPlanes(0.5f, 500.0f);
    CHECK_NEAR(cam.GetNearPlane(), 0.5f, 1e-7f);
    CHECK_NEAR(cam.GetFarPlane(), 500.0f, 1e-4f);

    cam.SetClipPlanes(-1.0f, 100.0f);
    CHECK(cam.GetNearPlane() > 0.0f);
    CHECK(cam.GetFarPlane() > cam.GetNearPlane());

    cam.SetClipPlanes(10.0f, 5.0f);
    CHECK(cam.GetNearPlane() > 0.0f);
    CHECK(cam.GetFarPlane() > cam.GetNearPlane());

    cam.SetClipPlanes(2.0f, 2.0f);
    CHECK(cam.GetFarPlane() > cam.GetNearPlane());

    cam.SetClipPlanes(kNaN, kNaN);
    CHECK(cam.GetNearPlane() > 0.0f);
    CHECK(cam.GetFarPlane() > cam.GetNearPlane());
    CHECK(IsFinite(cam.GetProjection()));
}

TEST_CASE("Camera: GetViewProjection equals View * Projection")
{
    Camera cam;
    cam.SetPosition({ 3.0f, 4.0f, -5.0f });
    cam.SetOrientation(0.4f, 0.2f, 0.1f);
    cam.SetViewport({ 0.0f, 0.0f, 1280.0f, 720.0f, 0.0f, 1.0f });
    CHECK(NearlyEqual(cam.GetViewProjection(), cam.GetView() * cam.GetProjection()));

    // Still consistent after changing things (lazy rebuild).
    cam.SetPosition({ -1.0f, 0.0f, 0.0f });
    cam.SetFieldOfView(45.0f);
    CHECK(NearlyEqual(cam.GetViewProjection(), cam.GetView() * cam.GetProjection()));
    cam.SetProjectionType(ProjectionType::Orthographic);
    CHECK(NearlyEqual(cam.GetViewProjection(), cam.GetView() * cam.GetProjection()));
}

TEST_CASE("Camera: Project of the look-at target lands at the viewport centre")
{
    Camera cam;
    cam.SetPosition({ 5.0f, 3.0f, -8.0f });
    const Vector3 target{ -2.0f, 1.0f, 6.0f };
    cam.LookAt(target);

    cam.SetViewport({ 0.0f, 0.0f, 1280.0f, 720.0f, 0.0f, 1.0f });
    ProjectionResult r = cam.Project(target);
    CHECK(r.IsVisible());
    CHECK_NEAR(r.Screen.x, 640.0f, 1e-2f);
    CHECK_NEAR(r.Screen.y, 360.0f, 1e-2f);
    CHECK_NEAR(r.ClipW, Distance(cam.GetPosition(), target), 1e-3f);

    // Viewport with a TopLeft offset.
    cam.SetViewport({ 100.0f, 50.0f, 400.0f, 300.0f, 0.0f, 1.0f });
    r = cam.Project(target);
    CHECK(r.IsVisible());
    CHECK_NEAR(r.Screen.x, 300.0f, 1e-2f);
    CHECK_NEAR(r.Screen.y, 200.0f, 1e-2f);

    // A point to the right of the target projects to the right of the centre; above -> smaller y.
    const ProjectionResult right = cam.Project(target + cam.GetRight());
    CHECK(right.Screen.x > 300.0f);
    const ProjectionResult up = cam.Project(target + cam.GetUp());
    CHECK(up.Screen.y < 200.0f);
}

TEST_CASE("Camera: perspective vs orthographic")
{
    Camera cam; // at (0,0,-10) looking down +Z
    cam.SetViewport({ 0.0f, 0.0f, 1000.0f, 1000.0f, 0.0f, 1.0f });

    // Perspective: an off-axis point approaches the centre with depth.
    const float nearX = cam.Project({ 1.0f, 0.0f, 0.0f }).Screen.x;
    const float farX  = cam.Project({ 1.0f, 0.0f, 90.0f }).Screen.x;
    CHECK(nearX > farX);
    CHECK(farX > 500.0f);

    cam.SetProjectionType(ProjectionType::Orthographic);
    CHECK(cam.GetProjectionType() == ProjectionType::Orthographic);
    cam.SetOrthographicHeight(20.0f);
    CHECK_NEAR(cam.GetOrthographicHeight(), 20.0f, 1e-6f);
    const ProjectionResult a = cam.Project({ 1.0f, 0.0f, 0.0f });
    const ProjectionResult b = cam.Project({ 1.0f, 0.0f, 50.0f });
    const ProjectionResult c = cam.Project({ 1.0f, 0.0f, 500.0f });
    CHECK(a.IsVisible() && b.IsVisible() && c.IsVisible());
    CHECK_NEAR(a.Screen.x, b.Screen.x, 1e-3f);
    CHECK_NEAR(a.Screen.x, c.Screen.x, 1e-3f);
    // Height 20 world units over 1000 px: 1 unit = 50 px.
    CHECK_NEAR(a.Screen.x, 550.0f, 1e-2f);
    CHECK(a.Depth < b.Depth);
}

// ============================================================================
// Animation
// ============================================================================

TEST_CASE("Animation: every easing maps 0->0 and 1->1, t clamped")
{
    for (Easing::Type type : kAllEasings)
    {
        CHECK_NEAR(Easing::Apply(type, 0.0f), 0.0f, 1e-4f);
        CHECK_NEAR(Easing::Apply(type, 1.0f), 1.0f, 1e-4f);
        CHECK_NEAR(Easing::Apply(type, -5.0f), 0.0f, 1e-4f);
        CHECK_NEAR(Easing::Apply(type, 7.0f), 1.0f, 1e-4f);
        CHECK(IsFinite(Easing::Apply(type, 0.37f)));
        CHECK(!Easing::Name(type).empty());
    }
    CHECK_NEAR(Easing::Apply(Easing::Type::Linear, 0.3f), 0.3f, 1e-6f);
    CHECK_NEAR(Easing::Apply(Easing::Type::EaseIn, 0.5f), 0.25f, 1e-6f);
    CHECK_NEAR(Easing::Apply(Easing::Type::EaseOut, 0.5f), 0.75f, 1e-6f);
    CHECK_NEAR(Easing::Apply(Easing::Type::EaseInOut, 0.5f), 0.5f, 1e-6f);
    CHECK_NEAR(Easing::Apply(Easing::Type::SmoothStep, 0.5f), 0.5f, 1e-6f);
    // EaseOutBack overshoots somewhere in between.
    bool overshoot = false;
    for (int i = 1; i < 100; ++i)
        overshoot = overshoot || Easing::Apply(Easing::Type::EaseOutBack, static_cast<float>(i) / 100.0f) > 1.0f;
    CHECK(overshoot);
}

TEST_CASE("Animation: Tween reaches target, IsComplete exactly at duration")
{
    Tween<float> tw(0.0f, 10.0f, 1.0f, Easing::Type::Linear);
    CHECK(!tw.IsComplete());
    CHECK_NEAR(tw.Value(), 0.0f, 0.0f);
    CHECK_NEAR(tw.Update(0.25f), 2.5f, 1e-5f);
    CHECK(!tw.IsComplete());
    CHECK_NEAR(tw.Progress(), 0.25f, 1e-6f);
    CHECK_NEAR(tw.Update(0.5f), 7.5f, 1e-5f);
    CHECK(!tw.IsComplete());
    tw.Update(0.25f); // elapsed == duration exactly
    CHECK(tw.IsComplete());
    CHECK_NEAR(tw.Value(), 10.0f, 0.0f);
    tw.Update(5.0f);
    CHECK_NEAR(tw.Value(), 10.0f, 0.0f);
    CHECK_NEAR(tw.Progress(), 1.0f, 0.0f);

    // Overshooting dt lands exactly on the target.
    Tween<float> t2(1.0f, 3.0f, 0.5f, Easing::Type::EaseOutElastic);
    t2.Update(10.0f);
    CHECK(t2.IsComplete());
    CHECK_NEAR(t2.Value(), 3.0f, 0.0f);

    // Negative dt doesn't go backwards.
    Tween<float> t3(0.0f, 1.0f, 1.0f, Easing::Type::Linear);
    t3.Update(0.5f);
    t3.Update(-1.0f);
    CHECK_NEAR(t3.Value(), 0.5f, 1e-6f);

    // Restart / Finish.
    t3.Restart();
    CHECK_NEAR(t3.Value(), 0.0f, 0.0f);
    CHECK(!t3.IsComplete());
    t3.Finish();
    CHECK(t3.IsComplete());
    CHECK_NEAR(t3.Value(), 1.0f, 0.0f);
}

TEST_CASE("Animation: zero-duration Tween completes immediately")
{
    Tween<float> tw(2.0f, 5.0f, 0.0f);
    CHECK(tw.IsComplete());
    CHECK_NEAR(tw.Value(), 5.0f, 0.0f);
    CHECK_NEAR(tw.Progress(), 1.0f, 0.0f);
    tw.Update(0.1f);
    CHECK_NEAR(tw.Value(), 5.0f, 0.0f);

    Tween<float> neg(2.0f, 5.0f, -1.0f);
    CHECK(neg.IsComplete());
    CHECK_NEAR(neg.Value(), 5.0f, 0.0f);
    CHECK(neg.Duration() == 0.0f);

    const Tween<float> def;
    CHECK(def.IsComplete());
}

TEST_CASE("Animation: Tween Retarget starts from the current value")
{
    Tween<float> tw(0.0f, 10.0f, 1.0f, Easing::Type::Linear);
    tw.Update(0.5f);
    CHECK_NEAR(tw.Value(), 5.0f, 1e-5f);
    tw.Retarget(-5.0f);
    CHECK(!tw.IsComplete());
    CHECK_NEAR(tw.Value(), 5.0f, 1e-5f);
    CHECK_NEAR(tw.Target(), -5.0f, 0.0f);
    CHECK_NEAR(tw.Progress(), 0.0f, 0.0f);
    CHECK_NEAR(tw.Update(0.5f), 0.0f, 1e-5f); // halfway from 5 to -5
    tw.Update(0.5f);
    CHECK(tw.IsComplete());
    CHECK_NEAR(tw.Value(), -5.0f, 1e-6f);

    // Retarget after completion restarts the motion.
    tw.Retarget(5.0f);
    CHECK(!tw.IsComplete());
    CHECK_NEAR(tw.Update(0.25f), -2.5f, 1e-5f);
}

TEST_CASE("Animation: Tween Loop and PingPong")
{
    Tween<float> loop(0.0f, 1.0f, 1.0f, Easing::Type::Linear, LoopMode::Loop);
    CHECK_NEAR(loop.Update(0.25f), 0.25f, 1e-5f);
    CHECK_NEAR(loop.Update(1.0f), 0.25f, 1e-5f);  // elapsed 1.25 -> wraps
    CHECK_NEAR(loop.Update(0.5f), 0.75f, 1e-5f);  // 1.75
    CHECK(!loop.IsComplete());
    loop.Update(100.0f);
    CHECK(!loop.IsComplete());

    Tween<float> pp(0.0f, 1.0f, 1.0f, Easing::Type::Linear, LoopMode::PingPong);
    CHECK_NEAR(pp.Update(0.25f), 0.25f, 1e-5f);  // forward
    CHECK_NEAR(pp.Update(1.0f), 0.75f, 1e-5f);   // 1.25: going back
    CHECK_NEAR(pp.Update(0.5f), 0.25f, 1e-5f);   // 1.75: still going back
    CHECK_NEAR(pp.Update(0.5f), 0.25f, 1e-5f);   // 2.25: forward again
    CHECK(!pp.IsComplete());
}

namespace
{
    template <typename T>
    T SimulateSpring(float zeta, int steps, const T& start, const T& target, float freq = 2.0f)
    {
        Spring<T> s(start, freq, zeta);
        s.SetTarget(target);
        const float dt = 1.0f / static_cast<float>(steps);
        for (int i = 0; i < steps; ++i)
            s.Update(dt);
        return s.Value();
    }
}

TEST_CASE("Animation: Spring is frame-rate independent")
{
    for (float zeta : { 0.3f, 1.0f, 2.5f })
    {
        const float v60  = SimulateSpring(zeta, 60, 0.0f, 1.0f);
        const float v240 = SimulateSpring(zeta, 240, 0.0f, 1.0f);
        const float v1   = SimulateSpring(zeta, 1, 0.0f, 1.0f);
        CHECK_NEAR(v60, v240, 1e-4f);
        CHECK_NEAR(v60, v1, 1e-4f);
        CHECK(IsFinite(v60));
    }
    // Under-damped overshoots, critically/over-damped don't.
    {
        Spring<float> s(0.0f, 2.0f, 0.2f);
        s.SetTarget(1.0f);
        float peak = 0.0f;
        for (int i = 0; i < 240; ++i)
            peak = std::max(peak, s.Update(1.0f / 120.0f));
        CHECK(peak > 1.0f);
    }
    for (float zeta : { 1.0f, 3.0f })
    {
        Spring<float> s(0.0f, 2.0f, zeta);
        s.SetTarget(1.0f);
        float peak = 0.0f;
        for (int i = 0; i < 600; ++i)
            peak = std::max(peak, s.Update(1.0f / 120.0f));
        CHECK(peak <= 1.0f + 1e-5f);
    }
    // Vector type works the same way.
    const Vector2 a = SimulateSpring(0.5f, 60, Vector2(0, 0), Vector2(3, -2));
    const Vector2 b = SimulateSpring(0.5f, 1, Vector2(0, 0), Vector2(3, -2));
    CHECK_NEAR(a.x, b.x, 1e-4f);
    CHECK_NEAR(a.y, b.y, 1e-4f);
}

TEST_CASE("Animation: Spring converges and settles")
{
    for (float zeta : { 0.3f, 1.0f, 2.0f })
    {
        Spring<float> s(0.0f, 2.0f, zeta);
        s.SetTarget(10.0f);
        CHECK(!s.IsSettled());
        for (int i = 0; i < 60 * 10; ++i)
            s.Update(1.0f / 60.0f);
        CHECK_NEAR(s.Value(), 10.0f, 1e-3f);
        CHECK(s.IsSettled());
    }
    // dt <= 0 doesn't move.
    Spring<float> s(0.0f);
    s.SetTarget(1.0f);
    CHECK_NEAR(s.Update(0.0f), 0.0f, 0.0f);
    CHECK_NEAR(s.Update(-1.0f), 0.0f, 0.0f);
    // Snap teleports without velocity.
    s.Snap(5.0f);
    CHECK(s.IsSettled());
    CHECK_NEAR(s.Value(), 5.0f, 0.0f);
    CHECK_NEAR(s.Velocity(), 0.0f, 0.0f);
    // An impulse moves it away, then it comes back.
    s.AddImpulse(3.0f);
    s.Update(0.05f);
    CHECK(s.Value() > 5.0f);
    for (int i = 0; i < 600; ++i)
        s.Update(1.0f / 60.0f);
    CHECK(s.IsSettled());
}

TEST_CASE("Animation: ExpDecay dt-split invariance")
{
    const float once = ExpDecay(0.0f, 10.0f, 5.0f, 0.2f);
    const float twice = ExpDecay(ExpDecay(0.0f, 10.0f, 5.0f, 0.1f), 10.0f, 5.0f, 0.1f);
    CHECK_NEAR(once, twice, 1e-5f);
    CHECK_NEAR(once, 10.0f * (1.0f - std::exp(-1.0f)), 1e-5f);

    float many = 0.0f;
    for (int i = 0; i < 100; ++i)
        many = ExpDecay(many, 10.0f, 5.0f, 0.002f);
    CHECK_NEAR(once, many, 1e-4f);

    CHECK_NEAR(ExpDecay(3.0f, 10.0f, 5.0f, 0.0f), 3.0f, 0.0f);
    CHECK_NEAR(ExpDecay(3.0f, 10.0f, 5.0f, 100.0f), 10.0f, 1e-5f);

    const Vector2 v = ExpDecay(Vector2(0, 0), Vector2(10, 20), 5.0f, 0.2f);
    CHECK_NEAR(v.x, once, 1e-5f);
    CHECK_NEAR(v.y, 2.0f * once, 1e-4f);
}

TEST_CASE("Animation: Tween<Color> and Tween<Vector2> interpolate")
{
    ColorTransition ct(Colors::Black, Colors::White, 1.0f, Easing::Type::Linear);
    const Color& mid = ct.Update(0.5f);
    CHECK_NEAR(mid.r, 0.5f, 1e-5f);
    CHECK_NEAR(mid.g, 0.5f, 1e-5f);
    CHECK_NEAR(mid.b, 0.5f, 1e-5f);
    CHECK_NEAR(mid.a, 1.0f, 1e-5f);
    ct.Update(0.5f);
    CHECK(ct.Value() == Colors::White);

    PositionTransition pt(Vector2(0, 0), Vector2(100, -50), 2.0f, Easing::Type::Linear);
    const Vector2 p = pt.Update(0.5f);
    CHECK_NEAR(p.x, 25.0f, 1e-4f);
    CHECK_NEAR(p.y, -12.5f, 1e-4f);
    pt.Update(2.0f);
    CHECK(pt.Value() == Vector2(100, -50));

    Tween<Vector3> v3(Vector3(0, 0, 0), Vector3(1, 2, 3), 1.0f, Easing::Type::Linear);
    CHECK(Near3(v3.Update(0.5f), { 0.5f, 1.0f, 1.5f }, 1e-5f));

    Spring<Color> sc(Colors::Black, 3.0f, 1.0f);
    sc.SetTarget(Colors::Red);
    for (int i = 0; i < 600; ++i)
        sc.Update(1.0f / 60.0f);
    CHECK(sc.IsSettled());
    CHECK_NEAR(sc.Value().r, 1.0f, 1e-3f);
}

// ============================================================================
// Timer
// ============================================================================

TEST_CASE("Timer: start/stop accumulation, Reset, Restart")
{
    using namespace std::chrono_literals;

    Timer stopped(false);
    CHECK(!stopped.IsRunning());
    std::this_thread::sleep_for(5ms);
    CHECK(stopped.ElapsedSeconds() == 0.0);

    Timer t; // starts immediately
    CHECK(t.IsRunning());
    std::this_thread::sleep_for(10ms);
    t.Stop();
    CHECK(!t.IsRunning());
    const double first = t.ElapsedMilliseconds();
    CHECK(first >= 9.0);
    std::this_thread::sleep_for(10ms);
    CHECK(t.ElapsedMilliseconds() == first); // stopped timer doesn't advance

    t.Start();
    t.Start(); // no-op while running
    std::this_thread::sleep_for(10ms);
    const double second = t.ElapsedMilliseconds();
    CHECK(second >= first + 9.0);
    CHECK(second < first + 500.0);
    CHECK_NEAR(t.ElapsedSeconds() * 1000.0, t.ElapsedMilliseconds(), 1.0);

    // Reset keeps the running state.
    t.Reset();
    CHECK(t.IsRunning());
    CHECK(t.ElapsedMilliseconds() < 5.0);
    t.Stop();
    t.Reset();
    CHECK(!t.IsRunning());
    CHECK(t.ElapsedSeconds() == 0.0);

    t.Restart();
    CHECK(t.IsRunning());
    CHECK(t.ElapsedMilliseconds() < 5.0);
}

TEST_CASE("Timer: FrameTimer clamps large deltas")
{
    using namespace std::chrono_literals;
    FrameTimer ft(0.005f);
    CHECK(ft.FrameCount() == 0);
    std::this_thread::sleep_for(20ms);
    const float dt = ft.Tick();
    CHECK(dt <= 0.005f + 1e-7f);
    CHECK_NEAR(dt, 0.005f, 1e-6f);
    CHECK(ft.DeltaSeconds() == dt);
    CHECK(ft.UnclampedDeltaSeconds() >= 0.015f);
    CHECK(ft.FrameCount() == 1);
    CHECK_NEAR(ft.TotalSeconds(), 0.005, 1e-6);

    // Short frame: not clamped.
    FrameTimer ft2(1.0f);
    std::this_thread::sleep_for(2ms);
    const float dt2 = ft2.Tick();
    CHECK(dt2 >= 0.0015f);
    CHECK(dt2 < 0.5f);
    CHECK(ft2.DeltaSeconds() == ft2.UnclampedDeltaSeconds());

    ft.Reset();
    CHECK(ft.FrameCount() == 0);
    CHECK(ft.TotalSeconds() == 0.0);
}

TEST_CASE("Timer: FrameLimiter paces at the target FPS")
{
    FrameLimiter limiter;
    CHECK(limiter.GetTargetFPS() == 0);
    // Disabled: returns immediately.
    {
        const Timer t;
        for (int i = 0; i < 100; ++i)
            limiter.Wait();
        CHECK(t.ElapsedMilliseconds() < 50.0);
    }

    limiter.SetTargetFPS(200);
    CHECK(limiter.GetTargetFPS() == 200);
    const Timer t;
    for (int i = 0; i < 20; ++i)
        limiter.Wait();
    const double ms = t.ElapsedMilliseconds();
    CHECK(ms >= 90.0);
    CHECK(ms < 1000.0);
}
