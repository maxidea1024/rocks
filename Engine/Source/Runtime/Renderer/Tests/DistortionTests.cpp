#include <Core/Math/MathUtility.h>
#include <Renderer/Distortion.h>
#include <TestSupport/Test.h>

// RS5c 굴절 offset CPU 참조 시험이다(Docs/Design/Renderer 28.4절 — UE DistortionCommon.ush).
// 기대값은 손 계산이다: 256 × 256 view(버퍼 같음), viewToClip[0][0] = 1이면 viewport offset o의
// buffer offset은 (o.x × 256 × 0.00023, −o.y × 256 × 0.00023)이다.
using namespace rocks;

namespace distortion_tests_file {

namespace {

constexpr double ViewPixels = 256.0;
constexpr double Scale = ViewPixels * render::DistortionOffsetFudge;
constexpr double Tolerance = 1.0e-12;

render::DistortionView SquareView() noexcept {
    render::DistortionView view;
    view.renderWidth = ViewPixels;
    view.renderHeight = ViewPixels;
    view.bufferWidth = ViewPixels;
    view.bufferHeight = ViewPixels;
    view.viewToClip00 = 1.0;
    return view;
}

bool Near(double actual, double expected) noexcept {
    return math::Abs(actual - expected) <= Tolerance;
}

} // namespace

TEST(Distortion_OffsetMethods) {
    const render::DistortionView view = SquareView();
    render::DistortionSurface surface;
    surface.method = material::RefractionMethod::Offset2D;
    surface.data = Vec2d(0.5, -0.3);
    render::DistortionOffset offset = render::ComputeDistortionOffset(surface, view);
    CHECK(!offset.clipped);
    CHECK(Near(offset.offset.x, 0.5 * Scale) && Near(offset.offset.y, 0.3 * Scale));

    // IOR: view 법선 xy × (IOR − 1).
    surface.method = material::RefractionMethod::IndexOfRefraction;
    surface.viewNormal = Vec3d(0.6, -0.8, 0.0);
    surface.data = Vec2d(1.5, 0.0);
    offset = render::ComputeDistortionOffset(surface, view);
    CHECK(Near(offset.offset.x, 0.3 * Scale) && Near(offset.offset.y, 0.4 * Scale));

    // PixelNormalOffset: (정점 법선 − 픽셀 법선)xy × (세기 − 1).
    surface.method = material::RefractionMethod::PixelNormalOffset;
    surface.vertexViewNormal = Vec3d(0.0, 0.0, -1.0);
    surface.data = Vec2d(3.0, 0.0);
    offset = render::ComputeDistortionOffset(surface, view);
    CHECK(Near(offset.offset.x, -1.2 * Scale) && Near(offset.offset.y, -1.6 * Scale));

    // FromF0: F0 0.04 → IOR 1.5(2 / (1 − 0.2) − 1).
    surface.method = material::RefractionMethod::IndexOfRefractionFromF0;
    surface.f0 = Vec3d(0.04, 0.01, 0.02);
    offset = render::ComputeDistortionOffset(surface, view);
    CHECK(Near(offset.offset.x, 0.3 * Scale) && Near(offset.offset.y, 0.4 * Scale));

    // None은 0이라 버린다.
    surface.method = material::RefractionMethod::None;
    CHECK(render::ComputeDistortionOffset(surface, view).clipped);
}

TEST(Distortion_SubPixelOffsetIsClipped) {
    const render::DistortionView view = SquareView();
    render::DistortionSurface surface;
    surface.method = material::RefractionMethod::Offset2D;
    // 1/256보다 작은 두 축은 버린다(UE TryToClip), 한 축만 넘어도 그린다.
    surface.data = Vec2d(0.9 / ViewPixels, -0.9 / ViewPixels);
    CHECK(render::ComputeDistortionOffset(surface, view).clipped);
    surface.data = Vec2d(1.1 / ViewPixels, 0.0);
    CHECK(!render::ComputeDistortionOffset(surface, view).clipped);
}

TEST(Distortion_AspectAndFieldOfView) {
    render::DistortionView view = SquareView();
    view.renderWidth = 512.0;
    view.bufferWidth = 512.0;
    view.viewToClip00 = 2.0;
    render::DistortionSurface surface;
    surface.method = material::RefractionMethod::Offset2D;
    surface.data = Vec2d(0.25, 0.25);
    const render::DistortionOffset offset = render::ComputeDistortionOffset(surface, view);
    // x: 0.25 × 512 × 0.00023 × 2, y: −0.25 × 256 × 0.00023 × (512/256) × 2.
    CHECK(Near(offset.offset.x, 0.25 * 512.0 * render::DistortionOffsetFudge * 2.0));
    CHECK(Near(offset.offset.y, -0.25 * 256.0 * render::DistortionOffsetFudge * 4.0));
}

TEST(Distortion_DepthWeight) {
    // bias 0: 장면이 1 cm 이상 뒤면 1, 앞이면 0, 사이는 선형이다.
    CHECK(Near(render::DistortionDepthWeight(300.0, 200.0, 0.0), 1.0));
    CHECK(Near(render::DistortionDepthWeight(200.5, 200.0, 0.0), 0.5));
    CHECK(Near(render::DistortionDepthWeight(150.0, 200.0, 0.0), 0.0));
    // depth bias 20: bias −20, 폭 10 — (Z − Z₀)/10 − 20.
    CHECK(Near(render::DistortionDepthWeight(405.0, 200.0, 20.0), 0.5));
    // 폭 상한 50(bias 200 → 폭 100이 아니라 50).
    CHECK(Near(render::DistortionDepthWeight(10225.0, 200.0, 200.0), 0.5));
}

} // namespace distortion_tests_file
