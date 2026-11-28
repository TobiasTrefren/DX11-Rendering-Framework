// ProjectionTests.cpp: WorldToScreen edge cases with synthetic points and
// internally generated camera matrices, cross-checked against XMVector3Project.

#include "TestFramework.h"

#include "../Math/Camera.h"
#include "../Math/WorldToScreen.h"

#include <limits>
#include <random>

using namespace DirectX;
using namespace Gfx;

namespace
{
    constexpr Viewport kVp1080{ 0.0f, 0.0f, 1920.0f, 1080.0f, 0.0f, 1.0f };

    // Camera at (0,0,-10) looking down +Z (left-handed, the DirectX default).
    Matrix4x4 MakeViewProj(float width, float height, float nearZ = 0.1f, float farZ = 100.0f)
    {
        const XMMATRIX view = XMMatrixLookAtLH(XMVectorSet(0, 0, -10, 1), XMVectorZero(), XMVectorSet(0, 1, 0, 0));
        const XMMATRIX proj = XMMatrixPerspectiveFovLH(XMConvertToRadians(60.0f), width / height, nearZ, farZ);
        return Matrix4x4(XMMatrixMultiply(view, proj)); // row-vector order: view first
    }

    ProjectionResult Project(float x, float y, float z, const Matrix4x4& vp, const Viewport& v = kVp1080)
    {
        return WorldToScreen(Vector3{ x, y, z }, vp, v);
    }
}

TEST_CASE("Projection: origin projects to the viewport centre")
{
    const ProjectionResult r = Project(0, 0, 0, MakeViewProj(1920, 1080));
    CHECK(r.Status == ProjectionStatus::Visible);
    CHECK_NEAR(r.Screen.x, 960.0f, 1e-3f);
    CHECK_NEAR(r.Screen.y, 540.0f, 1e-3f);
    CHECK_NEAR(r.ClipW, 10.0f, 1e-4f);
}

TEST_CASE("Projection: DirectX axis orientation (+Y up in world, down on screen)")
{
    const Matrix4x4 vp = MakeViewProj(1920, 1080);
    CHECK(Project(1, 0, 0, vp).Screen.x > 960.0f);
    CHECK(Project(-1, 0, 0, vp).Screen.x < 960.0f);
    CHECK(Project(0, 1, 0, vp).Screen.y < 540.0f);
    CHECK(Project(0, -1, 0, vp).Screen.y > 540.0f);
}

TEST_CASE("Projection: matches XMVector3Project for random points")
{
    const XMMATRIX view = XMMatrixLookAtLH(XMVectorSet(3, 4, -12, 1), XMVectorSet(0, 1, 0, 1), XMVectorSet(0, 1, 0, 0));
    const XMMATRIX proj = XMMatrixPerspectiveFovLH(XMConvertToRadians(75.0f), 1600.0f / 900.0f, 0.5f, 200.0f);
    const XMMATRIX vp = XMMatrixMultiply(view, proj);
    const Viewport v{ 32.0f, 16.0f, 1600.0f, 900.0f, 0.0f, 1.0f };

    std::mt19937 rng(1234);
    std::uniform_real_distribution<float> d(-20.0f, 20.0f);
    int compared = 0;
    for (int i = 0; i < 2000; ++i)
    {
        const XMVECTOR p = XMVectorSet(d(rng), d(rng), d(rng), 1.0f);
        const ProjectionResult r = WorldToScreen(p, vp, v);
        if (r.Status == ProjectionStatus::BehindCamera)
            continue; // XMVector3Project mirrors these; WorldToScreen intentionally doesn't
        const XMVECTOR ref = XMVector3Project(p, v.TopLeftX, v.TopLeftY, v.Width, v.Height, v.MinDepth, v.MaxDepth,
                                              proj, view, XMMatrixIdentity());
        const float tol = 1e-3f * std::max(1.0f, std::fabs(XMVectorGetX(ref)) + std::fabs(XMVectorGetY(ref)));
        CHECK_NEAR(r.Screen.x, XMVectorGetX(ref), tol);
        CHECK_NEAR(r.Screen.y, XMVectorGetY(ref), tol);
        CHECK_NEAR(r.Depth, XMVectorGetZ(ref), 1e-4f * std::max(1.0f, std::fabs(XMVectorGetZ(ref))));
        ++compared;
    }
    CHECK(compared > 500);
}

TEST_CASE("Projection: behind the camera is classified, not mirrored")
{
    const Matrix4x4 vp = MakeViewProj(1920, 1080);
    ProjectionResult r = Project(0, 0, -20, vp);
    CHECK(r.Status == ProjectionStatus::BehindCamera);
    CHECK(!r.IsOnScreen());
    CHECK(r.ClipW < 0.0f);

    r = Project(-5, 5, -20, vp); // behind, to the left and up: stays left/up
    CHECK(r.Status == ProjectionStatus::BehindCamera);
    CHECK(r.Screen.x < 960.0f);
    CHECK(r.Screen.y < 540.0f);

    r = Project(3, 0, -10, vp); // exactly on the eye plane (w == 0)
    CHECK(r.Status == ProjectionStatus::BehindCamera);
    CHECK(IsFinite(r.Screen));
}

TEST_CASE("Projection: near/far depth clipping (D3D 0 <= z <= w)")
{
    const Matrix4x4 vp = MakeViewProj(1920, 1080, 1.0f, 50.0f);
    ProjectionResult r = Project(0, 0, -9.5f, vp);
    CHECK(r.Status == ProjectionStatus::DepthClipped);
    CHECK(r.IsOnScreen());
    CHECK(!r.IsVisible());
    CHECK(Project(0, 0, 45.0f, vp).Status == ProjectionStatus::DepthClipped);
    CHECK(Project(0, 0, -9.0f, vp).Status == ProjectionStatus::Visible); // exactly on near
    CHECK(Project(0, 0, 39.0f, vp).Status == ProjectionStatus::Visible); // exactly on far
}

TEST_CASE("Projection: off-screen on every side")
{
    const Matrix4x4 vp = MakeViewProj(1920, 1080);
    const ProjectionResult l = Project(-50, 0, 0, vp), r = Project(50, 0, 0, vp);
    const ProjectionResult u = Project(0, 50, 0, vp), d = Project(0, -50, 0, vp);
    CHECK(l.Status == ProjectionStatus::OffScreen && l.Screen.x < 0.0f);
    CHECK(r.Status == ProjectionStatus::OffScreen && r.Screen.x > 1920.0f);
    CHECK(u.Status == ProjectionStatus::OffScreen && u.Screen.y < 0.0f);
    CHECK(d.Status == ProjectionStatus::OffScreen && d.Screen.y > 1080.0f);
}

TEST_CASE("Projection: viewport edges are inclusive (identity matrix = clip space)")
{
    const Matrix4x4 id;
    ProjectionResult r = Project(-1, 1, 0.5f, id);
    CHECK(r.Status == ProjectionStatus::Visible);
    CHECK_NEAR(r.Screen.x, 0.0f, 1e-4f);
    CHECK_NEAR(r.Screen.y, 0.0f, 1e-4f);
    r = Project(1, -1, 0.5f, id);
    CHECK(r.Status == ProjectionStatus::Visible);
    CHECK_NEAR(r.Screen.x, 1920.0f, 1e-3f);
    CHECK_NEAR(r.Screen.y, 1080.0f, 1e-3f);
    CHECK(Project(1.001f, 0, 0.5f, id).Status == ProjectionStatus::OffScreen);
}

TEST_CASE("Projection: viewport offset and depth range")
{
    const Viewport v{ 100.0f, 50.0f, 800.0f, 600.0f, 0.2f, 0.8f };
    const ProjectionResult r = Project(0, 0, 0.5f, Matrix4x4{}, v);
    CHECK(r.Status == ProjectionStatus::Visible);
    CHECK_NEAR(r.Screen.x, 500.0f, 1e-4f);
    CHECK_NEAR(r.Screen.y, 350.0f, 1e-4f);
    CHECK_NEAR(r.Depth, 0.5f, 1e-6f);
    CHECK(Project(-1.1f, 0, 0.5f, Matrix4x4{}, v).Status == ProjectionStatus::OffScreen);
}

TEST_CASE("Projection: resolution independence")
{
    const Matrix4x4 id;
    const ProjectionResult a = Project(0.25f, -0.5f, 0.5f, id, { 0, 0, 1280, 720, 0, 1 });
    const ProjectionResult b = Project(0.25f, -0.5f, 0.5f, id, { 0, 0, 3840, 2160, 0, 1 });
    CHECK_NEAR(b.Screen.x, a.Screen.x * 3.0f, 1e-3f);
    CHECK_NEAR(b.Screen.y, a.Screen.y * 3.0f, 1e-3f);
    const ProjectionResult c = Project(0, 0, 0, MakeViewProj(3440, 1440), { 0, 0, 3440, 1440, 0, 1 });
    CHECK_NEAR(c.Screen.x, 1720.0f, 1e-3f);
    CHECK_NEAR(c.Screen.y, 720.0f, 1e-3f);
}

TEST_CASE("Projection: invalid inputs")
{
    const Matrix4x4 vp = MakeViewProj(1920, 1080);
    const float nan = std::numeric_limits<float>::quiet_NaN();
    const float inf = std::numeric_limits<float>::infinity();
    CHECK(Project(0, 0, 0, vp, { 0, 0, 0, 1080, 0, 1 }).Status == ProjectionStatus::Invalid);
    CHECK(Project(0, 0, 0, vp, { 0, 0, 1920, -1, 0, 1 }).Status == ProjectionStatus::Invalid);
    CHECK(Project(0, 0, 0, vp, { nan, 0, 1920, 1080, 0, 1 }).Status == ProjectionStatus::Invalid);
    CHECK(Project(nan, 0, 0, vp).Status == ProjectionStatus::Invalid);
    CHECK(Project(0, inf, 0, vp).Status == ProjectionStatus::Invalid);
}

TEST_CASE("Projection: reversed-Z and orthographic projections")
{
    const XMMATRIX view = XMMatrixLookAtLH(XMVectorSet(0, 0, -10, 1), XMVectorZero(), XMVectorSet(0, 1, 0, 0));
    const Matrix4x4 rev(XMMatrixMultiply(view, XMMatrixPerspectiveFovLH(XMConvertToRadians(60.0f), 16.0f / 9.0f, 100.0f, 0.1f)));
    const ProjectionResult nearP = Project(0, 0, -5, rev), farP = Project(0, 0, 50, rev);
    CHECK(nearP.IsVisible() && farP.IsVisible());
    CHECK(nearP.Depth > farP.Depth);
    CHECK(Project(0, 0, 95, rev).Status == ProjectionStatus::DepthClipped);

    const Matrix4x4 ortho(XMMatrixMultiply(view, XMMatrixOrthographicLH(20.0f, 11.25f, 0.1f, 100.0f)));
    const ProjectionResult o = Project(5, 0, 0, ortho);
    CHECK(o.IsVisible());
    CHECK_NEAR(o.Screen.x, 960.0f + 0.5f * 960.0f, 1e-2f);
    CHECK(Project(0, 0, -20, ortho).Status == ProjectionStatus::DepthClipped); // w == 1: never "behind"
}

TEST_CASE("Projection: batch equals single projections; bool overload")
{
    const Matrix4x4 vp = MakeViewProj(1920, 1080);
    const Vector3 pts[] = { { 0, 0, 0 }, { 0, 0, -20 }, { 50, 0, 0 }, { 1, 1, 1 }, { 0, 0, 200 } };
    constexpr std::size_t n = std::size(pts);
    ProjectionResult batch[n];
    CHECK(WorldToScreenBatch(pts, n, vp.Load(), kVp1080, batch) == 2);
    for (std::size_t i = 0; i < n; ++i)
    {
        const ProjectionResult single = WorldToScreen(pts[i], vp, kVp1080);
        CHECK(single.Status == batch[i].Status);
        CHECK(single.Screen == batch[i].Screen);
    }
    Vector2 out{ -7.0f, -7.0f };
    CHECK(!WorldToScreen(pts[1], vp, kVp1080, out));
    CHECK(out.x == -7.0f && out.y == -7.0f);
    CHECK(WorldToScreen(pts[0], vp, kVp1080, out));
    CHECK_NEAR(out.x, 960.0f, 1e-3f);
    CHECK(WorldToScreenBatch(nullptr, 3, vp.Load(), kVp1080, batch) == 0);
}

TEST_CASE("Projection: matrix order matters (view * proj, not proj * view)")
{
    const XMMATRIX view = XMMatrixLookAtLH(XMVectorSet(2, 3, -10, 1), XMVectorZero(), XMVectorSet(0, 1, 0, 0));
    const XMMATRIX proj = XMMatrixPerspectiveFovLH(XMConvertToRadians(60.0f), 16.0f / 9.0f, 0.1f, 100.0f);
    const ProjectionResult right = Project(1, 1, 1, Matrix4x4(XMMatrixMultiply(view, proj)));
    const ProjectionResult wrong = Project(1, 1, 1, Matrix4x4(XMMatrixMultiply(proj, view)));
    CHECK(right.IsVisible());
    CHECK(std::fabs(right.Screen.x - wrong.Screen.x) > 1.0f || right.Status != wrong.Status);
}

TEST_CASE("Projection: Camera::Project agrees with WorldToScreen")
{
    Camera cam;
    cam.SetViewport({ 40, 20, 1280, 720, 0, 1 });
    cam.SetPosition({ 4, 3, -8 });
    cam.LookAt({ 0, 0, 0 });
    const Vector3 p{ 0.5f, -0.25f, 1.0f };
    const ProjectionResult a = cam.Project(p);
    const ProjectionResult b = WorldToScreen(p, cam.GetViewProjection(), cam.GetViewport());
    CHECK(a.Status == b.Status);
    CHECK(NearlyEqual(a.Screen, b.Screen));
    const ProjectionResult c = cam.Project({ 0, 0, 0 });
    CHECK_NEAR(c.Screen.x, 40.0f + 640.0f, 1e-2f);
    CHECK_NEAR(c.Screen.y, 20.0f + 360.0f, 1e-2f);
}

// ---- Segment clipping -------------------------------------------------------------

TEST_CASE("Projection: segment fully visible equals endpoint projections")
{
    const Matrix4x4 vp = MakeViewProj(1920, 1080);
    Vector2 a, b;
    CHECK(WorldToScreenSegment({ -1, 0, 0 }, { 1, 1, 0 }, vp, kVp1080, a, b));
    CHECK(NearlyEqual(a, Project(-1, 0, 0, vp).Screen, 1e-3f));
    CHECK(NearlyEqual(b, Project(1, 1, 0, vp).Screen, 1e-3f));
}

TEST_CASE("Projection: segment crossing behind the camera is clipped at the near plane")
{
    const Matrix4x4 vp = MakeViewProj(1920, 1080, 0.5f, 100.0f);
    // Runs from in front of the camera to behind it, offset to the right.
    Vector2 a, b;
    CHECK(WorldToScreenSegment({ 0.2f, 0, 5 }, { 0.2f, 0, -30 }, vp, kVp1080, a, b));
    CHECK(IsFinite(a) && IsFinite(b));
    // Both clipped endpoints stay on the right half: no mirroring to the left.
    CHECK(a.x >= 960.0f - 1e-2f);
    CHECK(b.x >= 960.0f - 1e-2f);
    // Clipped points lie within the viewport (side planes are clipped too).
    CHECK(b.x <= 1920.0f + 1e-2f && b.y >= -1e-2f && b.y <= 1080.0f + 1e-2f);
}

TEST_CASE("Projection: segment entirely outside the frustum is rejected")
{
    const Matrix4x4 vp = MakeViewProj(1920, 1080);
    Vector2 a, b;
    CHECK(!WorldToScreenSegment({ -5, 0, -30 }, { 5, 0, -30 }, vp, kVp1080, a, b)); // behind
    CHECK(!WorldToScreenSegment({ 100, 0, 0 }, { 100, 5, 0 }, vp, kVp1080, a, b));  // far right
    CHECK(!WorldToScreenSegment({ 0, 0, 0 }, { 0, 1, 0 }, vp, Viewport{ 0, 0, 0, 0, 0, 1 }, a, b)); // invalid viewport
}

TEST_CASE("Projection: segment crossing the side of the view is clipped to the border")
{
    const Matrix4x4 vp = MakeViewProj(1920, 1080);
    Vector2 a, b;
    CHECK(WorldToScreenSegment({ 0, 0, 0 }, { 100, 0, 0 }, vp, kVp1080, a, b));
    CHECK_NEAR(a.x, 960.0f, 1e-2f);
    CHECK_NEAR(b.x, 1920.0f, 1e-1f);
    CHECK_NEAR(b.y, 540.0f, 1e-2f);
}
