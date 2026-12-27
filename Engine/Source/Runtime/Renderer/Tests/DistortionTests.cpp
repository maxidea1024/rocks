#include <Base/InitializerList.h>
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
    view.outputWidth = ViewPixels;
    view.outputHeight = ViewPixels;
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
    view.outputWidth = 512.0;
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

TEST(Distortion_RenderScaleKeepsScreenOffset) {
    // 렌더 배율만 바꾸면 화면 비율로 본 offset은 그대로다(UE UnscaledViewRect).
    render::DistortionView view = SquareView();
    render::DistortionSurface surface;
    surface.method = material::RefractionMethod::Offset2D;
    surface.data = Vec2d(0.5, -0.3);
    for (const double scale : {0.5, 1.0, 2.0}) {
        view.renderWidth = ViewPixels * scale;
        view.renderHeight = ViewPixels * scale;
        view.bufferWidth = view.renderWidth;
        view.bufferHeight = view.renderHeight;
        const render::DistortionOffset offset = render::ComputeDistortionOffset(surface, view);
        CHECK(Near(offset.offset.x, 0.5 * Scale) && Near(offset.offset.y, 0.3 * Scale));
    }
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

// 분리 반투명 판정(28.4.1절 RS5c2): 설정·분리 허용(28.4.2절 RS5c3)·굴절·1표본이 모두일 때만이다.
TEST(Distortion_SeparatedTranslucencyCondition) {
    CHECK(render::StandardTranslucencySeparated(true, true, true, 1));
    CHECK(!render::StandardTranslucencySeparated(false, true, true, 1));
    CHECK(!render::StandardTranslucencySeparated(true, false, true, 1));
    CHECK(!render::StandardTranslucencySeparated(true, true, false, 1));
    CHECK(!render::StandardTranslucencySeparated(true, true, true, 2));
    CHECK(!render::StandardTranslucencySeparated(true, true, true, 4));
}

// UE Merge 식: rgb = S·a·T + C, α = S.a·a·평균(T)이다.
TEST(Distortion_SeparatedCompositeMatchesUeMerge) {
    render::SeparatedTranslucency separated;
    separated.color = Vec3d(0.1, 0.2, 0.3);
    separated.alpha = 0.5;
    separated.transmittance = Vec3d(0.2, 0.4, 0.9);
    const Vec4d out = render::CompositeSeparatedTranslucency(Vec4d(1.0, 2.0, 4.0, 0.8), separated);
    CHECK(Near(out.x, 1.0 * 0.5 * 0.2 + 0.1));
    CHECK(Near(out.y, 2.0 * 0.5 * 0.4 + 0.2));
    CHECK(Near(out.z, 4.0 * 0.5 * 0.9 + 0.3));
    CHECK(Near(out.w, 0.8 * 0.5 * 0.5));
    // 비운 누적(clear 값)은 장면을 그대로 둔다.
    const Vec4d empty = render::CompositeSeparatedTranslucency(Vec4d(1.0, 2.0, 4.0, 0.8),
                                                               render::SeparatedTranslucency{});
    CHECK(Near(empty.x, 1.0) && Near(empty.y, 2.0) && Near(empty.z, 4.0) && Near(empty.w, 0.8));
}

// Modulate 뒤 Translucent 층: 손 계산 — S = 1, Modulate m = 0.5, 그 앞 Translucent c = 0.8·α 0.25.
// 직접: (1·0.5)(0.75) + 0.2 = 0.575. 분리: C = 0.2, a = 0.75, T = 0.5 → 1·0.75·0.5 + 0.2.
TEST(Distortion_SeparatedModulateThenTranslucent) {
    render::SeparatedTranslucency separated;
    render::AccumulateSeparatedTranslucency(separated, BlendMode::Modulate, Vec3d(0.5, 0.5, 0.5),
                                            1.0);
    render::AccumulateSeparatedTranslucency(separated, BlendMode::Translucent, Vec3d(0.8, 0.8, 0.8),
                                            0.25);
    CHECK(Near(separated.color.x, 0.2));
    CHECK(Near(separated.alpha, 0.75));
    CHECK(Near(separated.transmittance.x, 0.5));
    const Vec4d out = render::CompositeSeparatedTranslucency(Vec4d(1.0, 1.0, 1.0, 1.0), separated);
    CHECK(Near(out.x, 0.575));
}

// 블렌드 넷을 섞은 층 열(결정적 LCG)에서 분리 누적 합성 = 직접 블렌드다.
TEST(Distortion_SeparatedAccumulationMatchesDirectBlend) {
    constexpr uint32 Sequences = 256;
    constexpr uint32 MaxLayers = 6;
    constexpr double RelativeTolerance = 1.0e-12;
    const BlendMode modes[] = {BlendMode::Translucent, BlendMode::Additive, BlendMode::Modulate,
                               BlendMode::AlphaComposite};
    uint32 state = 0x2545F491u;
    auto next = [&state]() noexcept {
        state = state * 1664525u + 1013904223u;
        return static_cast<double>(state >> 8) / static_cast<double>(1u << 24);
    };
    uint32 mismatches = 0;
    for (uint32 sequence = 0; sequence < Sequences; ++sequence) {
        const Vec3d scene(next() * 4.0, next() * 4.0, next() * 4.0);
        Vec3d direct = scene;
        render::SeparatedTranslucency separated;
        const uint32 layers = 1 + sequence % MaxLayers;
        for (uint32 layer = 0; layer < layers; ++layer) {
            const BlendMode mode = modes[static_cast<uint32>(next() * 4.0) % 4u];
            const Vec3d rgb(next() * 2.0, next() * 2.0, next() * 2.0);
            // Additive PS는 α 0을 낸다(TranslucentPass.rsf — UE BasePassPixelShader).
            const double alpha = mode == BlendMode::Additive ? 0.0 : next();
            direct = render::BlendTranslucentDirect(direct, mode, rgb, alpha);
            render::AccumulateSeparatedTranslucency(separated, mode, rgb, alpha);
        }

        const Vec4d composed = render::CompositeSeparatedTranslucency(
            Vec4d(scene.x, scene.y, scene.z, 1.0), separated);
        const double actual[3] = {composed.x, composed.y, composed.z};
        const double expected[3] = {direct.x, direct.y, direct.z};
        for (uint32 channel = 0; channel < 3; ++channel) {
            const double bound = RelativeTolerance * (1.0 + math::Abs(expected[channel]));
            mismatches += math::Abs(actual[channel] - expected[channel]) <= bound ? 0u : 1u;
        }
    }

    CHECK(mismatches == 0);
}

} // namespace distortion_tests_file
