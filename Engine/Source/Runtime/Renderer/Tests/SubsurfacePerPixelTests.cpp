#include <Base/InitializerList.h>
#include <Core/Math/MathUtility.h>
#include <Platform/PlatformMath.h>
#include <Renderer/RenderSubsurfaceProfileTable.h>
#include <Renderer/SubsurfaceBurley.h>
#include <Renderer/SubsurfacePerPixel.h>
#include <Renderer/SubsurfaceSeparable.h>
#include <TestSupport/Test.h>

// 화소별 산란의 시험이다(Docs/Design/LayeredSurface 11.4절): 거리의 손 계산과 부호, 커널, 투과,
// 예약한 profile 번호다.
using namespace rocks;

namespace subsurface_per_pixel_tests_file {

namespace {

constexpr double Tolerance = 1.0e-9;
constexpr double PerPixelEncoded = 254.0 / 255.0;

bool Near(double actual, double expected, double tolerance = Tolerance) noexcept {
    return math::Abs(actual - expected) <= tolerance;
}

} // namespace

TEST(SubsurfacePerPixel_DistanceFromMeanFreePath) {
    // S₂(0.8) = 1.05, S₂(0) = 1.85 + 7 · 0.512 = 5.434, S₂(1) = 0.85 + 7 · 0.008 = 0.906.
    // 배율 0.6은 셰이더와 나누는 float 상수라 상대 오차가 4.0e-8쯤 있다.
    constexpr double DistanceTolerance = 1.0e-5;
    const Vec3d distance =
        render::SubsurfaceScatterDistance(Vec3d(1.0, 1.0, 2.0), Vec3d(0.8, 0.0, 1.0));
    CHECK(Near(distance.x, 10.0 / (0.6 * 1.05), DistanceTolerance));
    CHECK(Near(distance.y, 10.0 / (0.6 * 5.434), DistanceTolerance));
    CHECK(Near(distance.z, 20.0 / (0.6 * 0.906), DistanceTolerance));
}

TEST(SubsurfacePerPixel_CodeRoundTrip) {
    // 2^-6 → 0, 1 mm → 6/16, 2^10 → 1이고 밖은 자른다.
    const Vec3d code = render::EncodeSubsurfaceScatterDistance(Vec3d(0.0, 1.0, 4096.0));
    CHECK(code.x == 0.0 && Near(code.y, 0.375) && code.z == 1.0);
    for (uint32 step = 0; step <= 255; ++step) {
        const double value = step / 255.0;
        const Vec3d decoded = render::DecodeSubsurfaceScatterDistance(Vec3d(value, value, value));
        const Vec3d again = render::EncodeSubsurfaceScatterDistance(decoded);
        CHECK(Near(again.x, value, 1.0e-6));
    }

    // 8 bit로 반올림한 거리의 오차는 반 칸(2.2 %)이다.
    const double original = 7.3;
    const double stored =
        math::Floor(render::EncodeSubsurfaceScatterDistance(Vec3d(original, 0.0, 0.0)).x * 255.0 +
                    0.5) /
        255.0;
    const double restored = render::DecodeSubsurfaceScatterDistance(Vec3d(stored, 0.0, 0.0)).x;
    CHECK(math::Abs(restored / original - 1.0) < 0.0225);
}

TEST(SubsurfacePerPixel_BurleyParametersKeepDistance) {
    // 표본용 거리를 산란 배율로 나누면 원래 거리다.
    const render::SubsurfaceBurleyParameters parameters =
        render::PerPixelSubsurfaceBurleyParameters(Vec3d(1.0, 4.0, 2.0));
    const double value = parameters.surfaceAlbedo.w - 0.33;
    const double scaling = 3.5 + 100.0 * value * value * value * value;
    CHECK(Near(parameters.diffuseMeanFreePath.x / scaling, 1.0, 1.0e-6));
    CHECK(Near(parameters.diffuseMeanFreePath.y / scaling, 4.0, 1.0e-6));
    CHECK(parameters.diffuseMeanFreePath.w == parameters.diffuseMeanFreePath.y);
    CHECK(parameters.worldUnitScale == 1.0 && parameters.surfaceOpacity == 1.0);
}

TEST(SubsurfacePerPixel_KernelIntegratesTheProfile) {
    const Vec3d distance(1.0, 3.0, 0.5);
    for (const uint32 count : {6u, 9u, 13u}) {
        Vec3d total(0.0, 0.0, 0.0);
        double previousPosition = -1.0;
        for (uint32 index = 0; index < count; ++index) {
            const Vec4d sample = render::SubsurfacePerPixelKernel(distance, index, count);
            total = total + Vec3d(sample.x, sample.y, sample.z);
            // 반지름은 가장 긴 거리(y)로 정한다. 짧은 거리는 바깥 구간의 몫이 배정밀도의 끝자리보다
            // 작아 0이 된다.
            CHECK(sample.x >= 0.0 && sample.y > 0.0 && sample.z >= 0.0);
            CHECK(sample.w > previousPosition);
            previousPosition = sample.w;
        }

        // 구간의 합은 끝 구간까지의 누적 분포 ÷ 정규화 값이라 1에 가깝다.
        CHECK(Near(total.x, 1.0, 0.02) && Near(total.y, 1.0, 0.02) && Near(total.z, 1.0, 0.02));
        // 거리가 짧은 성분은 중심에 더 모인다.
        const Vec4d center = render::SubsurfacePerPixelKernel(distance, 0, count);
        CHECK(center.z > center.x && center.x > center.y);
        CHECK(center.w == 0.0);
    }

    // 마지막 표본은 4 × 반지름(cm) ÷ 1024다. 반지름은 가장 긴 거리 × 기준 산란 배율이다.
    const render::SubsurfaceBurleyParameters parameters =
        render::PerPixelSubsurfaceBurleyParameters(distance);
    CHECK(Near(render::SubsurfacePerPixelRadiusScale(distance),
               4.0 * parameters.diffuseMeanFreePath.w / 10.0 / 1024.0, 1.0e-6));
}

TEST(SubsurfacePerPixel_TransmittanceEnds) {
    const Vec3d path(2.0, 1.0, 0.0);
    const Vec3d albedo(0.8, 0.8, 0.8);
    const Vec3d none = render::SubsurfacePerPixelTransmittance(path, albedo, 0.0);
    CHECK(none.x == 1.0 && none.y == 1.0 && none.z == 1.0);
    // 평균 MFP가 1 cm라 광학 깊이 1은 두께 1 cm다. S₂ = 1.05.
    const Vec3d one = render::SubsurfacePerPixelTransmittance(path, albedo, 1.0);
    const auto expected = [](double falloff) noexcept {
        return 0.25 * (platform::PlatformMath::Exp(-falloff) +
                       3.0 * platform::PlatformMath::Exp(-falloff / 3.0));
    };
    CHECK(Near(one.x, expected(1.05 / 2.0), 1.0e-6));
    CHECK(Near(one.y, expected(1.05), 1.0e-6));
    CHECK(one.z < 1.0e-9);
}

TEST(SubsurfacePerPixel_ReservedProfileNumber) {
    CHECK(render::SubsurfaceIsPerPixel(254));
    CHECK(!render::SubsurfaceIsPerPixel(253) && !render::SubsurfaceIsPerPixel(255));
    CHECK(render::MaxSubsurfaceProfiles == 254);
    // 표에 없는 번호지만 행 0을 읽지 않는다: Burley이고 Tint와 opacity가 1이다.
    Vec4d texels[66] = {};
    texels[4] = Vec4d(0.0, 0.0, 0.0, 1.0);
    render::SubsurfaceAtlasView atlas;
    atlas.texels = Span<const Vec4d>(texels, 66);
    atlas.width = 66;
    atlas.rows = 1;
    CHECK(!render::SubsurfaceProfileUsesBurley(atlas, 0));
    CHECK(render::SubsurfaceProfileUsesBurley(atlas, 254));
    render::SubsurfaceSceneTexel texel;
    texel.profile = true;
    texel.profileEncoded = PerPixelEncoded;
    texel.scatterCode = Vec3d(0.375, 0.5, 0.25);
    const render::SubsurfaceRecombineProfile profile =
        render::SubsurfaceRecombineProfileOf(atlas, texel);
    CHECK(profile.tint.x == 1.0 && profile.tint.y == 1.0 && profile.tint.z == 1.0);
    CHECK(profile.opacity == 1.0);
    CHECK(Near(profile.radiusScale, render::SubsurfacePerPixelRadiusScale(Vec3d(1.0, 4.0, 0.25)),
               1.0e-9));
}

// 고른 색은 산란해도 그대로고, 경계에서는 거리가 긴 성분이 더 번진다.
TEST(SubsurfacePerPixel_SeparableBlursByDistance) {
    constexpr int32 Width = 64;
    render::SubsurfaceSceneTexel scene[Width];
    Vec4d input[Width];
    for (int32 x = 0; x < Width; ++x) {
        scene[x].profile = true;
        scene[x].profileEncoded = PerPixelEncoded;
        scene[x].depth = 100.0;
        scene[x].scatterCode = render::EncodeSubsurfaceScatterDistance(Vec3d(8.0, 2.0, 0.5));
        const double lit = x < Width / 2 ? 1.0 : 0.0;
        input[x] = Vec4d(lit, lit, lit, 100.0);
    }

    Vec4d texels[66] = {};
    render::SubsurfaceAtlasView atlas;
    atlas.texels = Span<const Vec4d>(texels, 66);
    atlas.width = 66;
    atlas.rows = 1;
    render::SubsurfaceSceneView view;
    view.texels = Span<const render::SubsurfaceSceneTexel>(scene, Width);
    view.extent = IntVec2(Width, 1);
    render::SubsurfaceImage image;
    image.texels = Span<const Vec4d>(input, Width);
    image.extent = IntVec2(Width, 1);
    render::SubsurfaceSeparableSettings settings;
    settings.viewport.rectSize = IntVec2(Width, 1);
    settings.viewport.extent = IntVec2(Width, 1);
    settings.renderSize = IntVec2(Width, 1);
    settings.halfRes = false;
    settings.sssScaleX = render::SubsurfaceScaleX(1.0, 1.0);
    settings.kernel = render::SubsurfaceKernelForSampleSet(2);
    // 경계 바로 바깥 화소다. 한 화소가 3.1 cm이고, UE와 같은 분리형 배율로 거리 8 mm의 커널은 표본
    // 여섯째(가중 0.11)가 0.75 화소, 일곱째부터 한 화소를 넘는다. 손 계산은 (0.19, 0.06, 0.02)다.
    const Vec4d outside = render::SubsurfaceSeparablePixel(image, view, atlas, settings, false,
                                                           IntVec2(Width / 2, 0), nullptr);
    CHECK(outside.x > outside.y + 0.01);
    CHECK(outside.y >= outside.z);
    CHECK(outside.x > 0.05 && outside.x < 0.5);
    for (Vec4d& value : input) {
        value = Vec4d(0.25, 0.5, 1.0, 100.0);
    }

    const Vec4d uniform = render::SubsurfaceSeparablePixel(image, view, atlas, settings, false,
                                                           IntVec2(Width / 2, 0), nullptr);
    CHECK(Near(uniform.x, 0.25, 1.0e-4) && Near(uniform.y, 0.5, 1.0e-4) &&
          Near(uniform.z, 1.0, 1.0e-4));
}

} // namespace subsurface_per_pixel_tests_file
