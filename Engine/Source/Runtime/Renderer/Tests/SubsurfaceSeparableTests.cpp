#include <Core/Math/MathUtility.h>
#include <Renderer/SubsurfaceSeparable.h>
#include <TestSupport/Test.h>

// RS9b3b 시험이다(Docs/Design/Renderer 32.8.4절): 표본 집합의 커널 열(UE r.SSS.SampleSet), 분리형
// 방향·입력 bilinear 범위(UE MainIndirectDispatchCS·UVViewportBilinear), 깊이 잡음(UE
// InterleavedGradientNoise — Python 기준 값), 텍스처 표본(bilinear·point), setup 한 픽셀(FullRes·
// HalfRes)과 분리형 한 픽셀(mask·깊이 차 가중·경계 tint)의 손 계산이다.
using namespace rocks;

namespace subsurface_separable_tests_file {

// 손 계산 비교 허용(double 식)이다.
constexpr double Tolerance = 1.0e-9;
// 깊이 잡음은 GPU와 같은 float 식이라 double Python 값과 1e-4 안이다(32.8.4절).
constexpr double NoiseTolerance = 1.0e-4;

bool Near(double actual, double expected, double tolerance = Tolerance) noexcept {
    return math::Abs(actual - expected) <= tolerance;
}

TEST(Renderer_SubsurfaceKernelFollowsSampleSet) {
    // UE: 0 → KERNEL2(6), 1 → KERNEL1(9), 2 → KERNEL0(13), 큰 값은 2로 자른다.
    const render::SubsurfaceKernelRange low = render::SubsurfaceKernelForSampleSet(0);
    const render::SubsurfaceKernelRange medium = render::SubsurfaceKernelForSampleSet(1);
    const render::SubsurfaceKernelRange high = render::SubsurfaceKernelForSampleSet(2);
    const render::SubsurfaceKernelRange clamped = render::SubsurfaceKernelForSampleSet(7);
    CHECK(low.column == 28 && low.count == 6);
    CHECK(medium.column == 19 && medium.count == 9);
    CHECK(high.column == 6 && high.count == 13);
    CHECK(clamped.column == high.column && clamped.count == high.count);
    CHECK(Near(render::SubsurfaceScaleZ(1.5, 2.0), 3.0));
}

TEST(Renderer_SubsurfaceSeparableDirectionAndRange) {
    render::SubsurfaceViewport viewport;
    viewport.rectMin = IntVec2(1, 2);
    viewport.rectSize = IntVec2(51, 39);
    viewport.extent = IntVec2(55, 45);
    // 가로 1024 × 51/55, 세로 1024 × 51/55 × 55/45 = 1024 × 51/45.
    const Vec2d horizontal = render::SubsurfaceSeparableDirection(viewport, false);
    const Vec2d vertical = render::SubsurfaceSeparableDirection(viewport, true);
    CHECK(Near(horizontal.x, 1024.0 * 51.0 / 55.0) && horizontal.y == 0.0);
    CHECK(vertical.x == 0.0 && Near(vertical.y, 1024.0 * 51.0 / 45.0));
    // bilinear 범위 ((1 + 0.5)/55, (2 + 0.5)/45)–((52 − 0.5)/55, (41 − 0.5)/45).
    const Vec4d range = render::SubsurfaceInputBilinearRange(viewport);
    CHECK(Near(range.x, 1.5 / 55.0) && Near(range.y, 2.5 / 45.0));
    CHECK(Near(range.z, 51.5 / 55.0) && Near(range.w, 40.5 / 45.0));
}

namespace {

// profile 번호가 number인 장면 texel이다.
render::SubsurfaceSceneTexel ProfileTexel(uint32 number) noexcept {
    render::SubsurfaceSceneTexel texel;
    texel.profile = true;
    texel.profileEncoded = number / 255.0;
    texel.opacity = 0.5;
    return texel;
}

} // namespace

TEST(Renderer_SubsurfaceDepthNoiseMatchesUe) {
    // Python 기준 값(UE InterleavedGradientNoise(uv, FrameId) — uv += FrameId × (47, 17) × 0.695).
    CHECK(Near(render::SubsurfaceDepthNoise(IntVec2(0, 0), 0), 0.0, NoiseTolerance));
    CHECK(Near(render::SubsurfaceDepthNoise(IntVec2(1, 0), 0), 0.555713357813584, NoiseTolerance));
    CHECK(Near(render::SubsurfaceDepthNoise(IntVec2(3, 5), 2), 0.8845966253879496, NoiseTolerance));
}

TEST(Renderer_SubsurfaceImageSamplesBilinearAndPoint) {
    // 2 × 2: (0, 0) 0, (1, 0) 1, (0, 1) 2, (1, 1) 3(모든 성분 같은 값).
    const Vec4d texels[4] = {Vec4d(0, 0, 0, 0), Vec4d(1, 1, 1, 1), Vec4d(2, 2, 2, 2),
                             Vec4d(3, 3, 3, 3)};
    render::SubsurfaceImage image;
    image.texels = Span<const Vec4d>(texels, 4);
    image.extent = IntVec2(2, 2);
    // texel 중심은 그 값, 네 texel 가운데는 평균, 가장자리 밖은 가장자리 texel로 자른다.
    CHECK(Near(render::SampleSubsurfaceImage(image, Vec2d(0.75, 0.25), true).x, 1.0));
    CHECK(Near(render::SampleSubsurfaceImage(image, Vec2d(0.5, 0.5), true).x, 1.5));
    CHECK(Near(render::SampleSubsurfaceImage(image, Vec2d(0.5, 0.25), true).x, 0.5));
    CHECK(Near(render::SampleSubsurfaceImage(image, Vec2d(1.0, 1.0), true).x, 3.0));
    // point는 floor(uv × extent)다.
    CHECK(Near(render::SampleSubsurfaceImage(image, Vec2d(0.5, 0.5), false).x, 3.0));
    CHECK(Near(render::SampleSubsurfaceImage(image, Vec2d(0.49, 0.51), false).x, 2.0));
}

TEST(Renderer_SubsurfaceSetupPixelFullResAndHalfRes) {
    // FullRes: rgb × DF(= a ÷ 휘도), 알파 = 깊이 + 잡음 × 깊이 ÷ 1024.
    render::SubsurfaceSceneTexel full[1];
    full[0].profile = true;
    full[0].color = Vec4d(1.0, 0.5, 0.25, 0.2);
    full[0].depth = 300.0;
    render::SubsurfaceSceneView fullScene;
    fullScene.texels = Span<const render::SubsurfaceSceneTexel>(full, 1);
    fullScene.extent = IntVec2(1, 1);
    render::SubsurfaceSeparableSettings settings;
    settings.viewport =
        render::ComputeSubsurfaceViewport(IntVec2(0, 0), IntVec2(1, 1), IntVec2(1, 1), false);
    settings.viewRectMin = IntVec2(0, 0);
    settings.renderSize = IntVec2(1, 1);
    settings.halfRes = false;
    settings.frameIndexMod8 = 3;
    const double luminance = 1.0 * 0.2126390059 + 0.5 * 0.7151686788 + 0.25 * 0.0721923154;
    const double factor = 0.2 / luminance;
    const Vec4d setup = render::SubsurfaceSetupPixel(fullScene, settings, IntVec2(0, 0));
    const double noise = render::SubsurfaceDepthNoise(IntVec2(0, 0), 3);
    CHECK(Near(setup.x, factor) && Near(setup.y, 0.5 * factor) && Near(setup.z, 0.25 * factor));
    CHECK(Near(setup.w, 300.0 + noise * 300.0 / 1024.0));

    // HalfRes: 장면 4 × 2, 산란 2 × 1. 픽셀 (0, 0)의 표본 넷은 texel (0, 1)·(1, 1)·(1, 0)·(0,
    // 0)이고 (1, 0)은 profile이 아니다. rgb는 셋의 평균, 깊이는 (10 + 20 + 30) ÷ 3이다.
    render::SubsurfaceSceneTexel half[8];
    const auto profileTexel = [](double value, double depth) noexcept {
        render::SubsurfaceSceneTexel texel;
        texel.profile = true;
        // a = 휘도라 DF = 1이다.
        texel.color = Vec4d(value, value, value, value);
        texel.depth = depth;
        return texel;
    };
    half[0] = profileTexel(1.0, 10.0);
    half[1].depth = 99.0;
    half[4] = profileTexel(2.0, 20.0);
    half[5] = profileTexel(6.0, 30.0);
    render::SubsurfaceSceneView halfScene;
    halfScene.texels = Span<const render::SubsurfaceSceneTexel>(half, 8);
    halfScene.extent = IntVec2(4, 2);
    settings.viewport =
        render::ComputeSubsurfaceViewport(IntVec2(0, 0), IntVec2(4, 2), IntVec2(4, 2), true);
    settings.renderSize = IntVec2(4, 2);
    settings.halfRes = true;
    const Vec4d averaged = render::SubsurfaceSetupPixel(halfScene, settings, IntVec2(0, 0));
    // 휘도 가중 합이 1이라 a = value면 DF = 1이다(가중 합 1.0000000001 — 허용 안).
    CHECK(Near(averaged.x, 3.0, 1.0e-8) && Near(averaged.w, 20.0));
}

TEST(Renderer_SubsurfaceSeparablePixelWeighsMaskDepthAndBleed) {
    // 가로 한 줄 8 texel(FullRes 8 × 1). 커널은 중심 0.5와 거리 1 texel 표본 0.25다(a = 1/3 → × 3 =
    // 1, finalStep = SSSScaleX ÷ 깊이 × 1024 × 세기 = 1/8 UV).
    Vec4d inputTexels[8];
    render::SubsurfaceSceneTexel scene[8];
    for (int32 index = 0; index < 8; ++index) {
        const double value = static_cast<double>(index);
        inputTexels[index] = Vec4d(value, 2.0 * value, 3.0 * value, 100.0);
        scene[index].profile = true;
        scene[index].opacity = 1.0;
    }

    // texel 2: 깊이 차 50/3(SSSScaleZ 1이면 s = 0.03 × 50/3 = 0.5), texel 4: 다른 profile(행 1 —
    // tint = 행 0의 BoundaryColorBleed 0.5, 가중 합에는 tint가 들어가지 않는다).
    inputTexels[2].w = 100.0 + 50.0 / 3.0;
    scene[4].profileEncoded = 1.0 / 255.0;
    constexpr uint32 AtlasWidth = 66;
    Vec4d atlasTexels[AtlasWidth * 2] = {};
    atlasTexels[4] = Vec4d(0.5, 0.5, 0.5, 0.0);
    atlasTexels[6] = Vec4d(0.5, 0.5, 0.5, 0.0);
    atlasTexels[7] = Vec4d(0.25, 0.25, 0.25, 1.0 / 3.0);
    render::SubsurfaceImage input;
    input.texels = Span<const Vec4d>(inputTexels, 8);
    input.extent = IntVec2(8, 1);
    render::SubsurfaceSceneView sceneView;
    sceneView.texels = Span<const render::SubsurfaceSceneTexel>(scene, 8);
    sceneView.extent = IntVec2(8, 1);
    render::SubsurfaceAtlasView atlas;
    atlas.texels = Span<const Vec4d>(atlasTexels, AtlasWidth * 2);
    atlas.width = AtlasWidth;
    atlas.rows = 2;
    render::SubsurfaceSeparableSettings settings;
    settings.viewport =
        render::ComputeSubsurfaceViewport(IntVec2(0, 0), IntVec2(8, 1), IntVec2(8, 1), false);
    settings.viewRectMin = IntVec2(0, 0);
    settings.renderSize = IntVec2(8, 1);
    settings.halfRes = false;
    settings.sssScaleX = 0.125 * 100.0 / 1024.0;
    settings.sssScaleZ = 1.0;
    settings.kernel = render::SubsurfaceKernelRange{6, 2};
    render::SubsurfaceSeparableTrace trace;
    const Vec4d out = render::SubsurfaceSeparablePixel(input, sceneView, atlas, settings, false,
                                                       IntVec2(3, 0), &trace);
    // 누적 x = 0.5 × 3 + 0.25 × (2 × 0.5 + 4 × 0.5), 가중 합 = 1e-5 + 0.5 + 0.25 × (0.5 + 1).
    const double divide = static_cast<double>(0.00001f) + 0.5 + 0.25 * 1.5;
    CHECK(Near(out.x, 2.25 / divide, 1.0e-7));
    CHECK(Near(out.y, 4.5 / divide, 1.0e-7));
    CHECK(Near(out.w, 100.0));
    CHECK(!trace.footprintMaskMixed && !trace.sceneTexelBoundary);
    // 이웃 둘(texel 2·4) 가운데 4가 다른 profile이고, 가장 먼 색 차는 texel 4의 z: |12 − 9| ÷ 9다.
    CHECK(trace.tapTinted);
    CHECK(Near(trace.tapColorDeviation, 3.0 / 9.0));
    // 세로 pass의 출력 알파는 mask다(세로 방향 표본은 한 줄 안에서 자른다).
    const Vec4d vertical = render::SubsurfaceSeparablePixel(input, sceneView, atlas, settings, true,
                                                            IntVec2(3, 0), nullptr);
    CHECK(Near(vertical.w, 1.0));
    // 깊이 0(산란 아님)이면 0이다.
    inputTexels[5].w = 0.0;
    const Vec4d empty = render::SubsurfaceSeparablePixel(input, sceneView, atlas, settings, false,
                                                         IntVec2(5, 0), nullptr);
    CHECK(empty.x == 0.0 && empty.w == 0.0);
}

// 재합성 profile 값과 HalfRes 섞기 비율(32.8.5절 RS9b3c — UE ComputeFullResLerp)이다.
TEST(Renderer_SubsurfaceRecombineProfileAndFullResLerp) {
    constexpr uint32 AtlasWidth = 66;
    Vec4d atlasTexels[AtlasWidth * 2] = {};
    atlasTexels[AtlasWidth + 0] = Vec4d(0.2, 0.4, 0.6, 0.9);
    // Kernel2 마지막 표본(열 28 + 5)의 a다. 다른 커널 열의 a는 읽지 않는다.
    atlasTexels[AtlasWidth + 33] = Vec4d(0.0, 0.0, 0.0, 0.5);
    atlasTexels[AtlasWidth + 18] = Vec4d(0.0, 0.0, 0.0, 0.9);
    atlasTexels[33] = Vec4d(0.0, 0.0, 0.0, 0.25);
    render::SubsurfaceAtlasView atlas;
    atlas.texels = Span<const Vec4d>(atlasTexels, AtlasWidth * 2);
    atlas.width = AtlasWidth;
    atlas.rows = 2;
    const render::SubsurfaceRecombineProfile profile =
        render::SubsurfaceRecombineProfileOf(atlas, ProfileTexel(1));
    CHECK(Near(profile.tint.x, 0.2) && Near(profile.tint.y, 0.4) && Near(profile.tint.z, 0.6));
    CHECK(Near(profile.radiusScale, 1.5));
    CHECK(profile.opacity == 0.5);
    // atlas 밖 행은 행 0이다(셰이더 SubsurfaceProfileRow).
    CHECK(Near(render::SubsurfaceRecombineProfileOf(atlas, ProfileTexel(5)).radiusScale, 0.75));
    // 깊이 1024, 배율 1이면 finalStep = SSSScaleX이고 PixelSizeRadius = finalStep × 2 × extent다
    // (extent 100 — 0.02 → 4, 0.0225 → 4.5, 0.03 → 6).
    CHECK(Near(render::SubsurfaceFullResLerp(1.0, 1.0, 0.02, 1024.0, 100.0), 0.0));
    CHECK(Near(render::SubsurfaceFullResLerp(1.0, 1.0, 0.0225, 1024.0, 100.0), 0.5));
    CHECK(Near(render::SubsurfaceFullResLerp(1.0, 1.0, 0.03, 1024.0, 100.0), 1.0));
    // opacity 0.05는 × 0.5, ProfileRadiusScale 2는 반경 × 2다.
    CHECK(Near(render::SubsurfaceFullResLerp(1.0, 0.05, 0.03, 1024.0, 100.0), 0.5));
    CHECK(Near(render::SubsurfaceFullResLerp(2.0, 1.0, 0.01125, 1024.0, 100.0), 0.5));
}

// 재합성 한 픽셀(UE SubsurfaceRecombinePS)이다: Tint × lerp 0은 Bypass 식과 같고, 산란 결과는
// 알파로 재정규화해 섞는다.
TEST(Renderer_SubsurfaceRecombineColorMixesScatterAndMatchesBypass) {
    // DF = 0.5가 되게 알파 = 휘도 ÷ 2다. base 0.5면 Bypass = rgb × (0.5 × 0.5 + 0.5) = 0.75 rgb다.
    const double luminance = 0.2126390059 * 1.0 + 0.7151686788 * 2.0 + 0.0721923154 * 3.0;
    const Vec4d color(1.0, 2.0, 3.0, luminance * 0.5);
    const Vec3d base(0.5, 0.5, 0.5);
    const Vec4d scatter(4.0, 4.0, 4.0, 2.0);
    const Vec3d bypass =
        render::SubsurfaceRecombineColor(color, base, scatter, Vec3d(1.0, 1.0, 1.0), 0.0);
    CHECK(Near(bypass.x, 0.75) && Near(bypass.y, 1.5) && Near(bypass.z, 2.25));
    const Vec3d zeroTint =
        render::SubsurfaceRecombineColor(color, base, scatter, Vec3d(0.0, 0.0, 0.0), 1.0);
    CHECK(zeroTint.x == bypass.x && zeroTint.y == bypass.y && zeroTint.z == bypass.z);
    // Tint 1·lerp 1: 확산 몫이 SSS = 4 ÷ 2 = 2로 바뀐다 → 2 × 0.5 + rgb × 0.5다.
    const Vec3d full =
        render::SubsurfaceRecombineColor(color, base, scatter, Vec3d(1.0, 1.0, 1.0), 1.0);
    CHECK(Near(full.x, 1.5) && Near(full.y, 2.0) && Near(full.z, 2.5));
    // Tint 0.5 × lerp 0.5 = 0.25: D + (2 − D) × 0.25(D = 0.5 rgb)다.
    const Vec3d quarter =
        render::SubsurfaceRecombineColor(color, base, scatter, Vec3d(0.5, 0.5, 0.5), 0.5);
    CHECK(Near(quarter.x, (0.5 + 1.5 * 0.25) * 0.5 + 0.5));
    CHECK(Near(quarter.z, (1.5 + 0.5 * 0.25) * 0.5 + 1.5));
    // 알파가 하한(1e-5)보다 작으면 하한으로 나눈다.
    const double floor = static_cast<double>(0.00001f);
    const Vec3d tiny = render::SubsurfaceRecombineColor(
        color, base, Vec4d(2.0 * floor, 0.0, 0.0, 0.0), Vec3d(1.0, 0.0, 0.0), 1.0);
    CHECK(Near(tiny.x, 2.0 * 0.5 + 0.5));
}

} // namespace subsurface_separable_tests_file
