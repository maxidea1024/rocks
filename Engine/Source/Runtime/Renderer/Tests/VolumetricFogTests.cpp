#include <Core/Math/MathUtility.h>
#include <Platform/PlatformMath.h>
#include <Renderer/RenderView.h>
#include <Renderer/VolumetricFog.h>
#include <TestSupport/Test.h>

// 볼륨 안개 CPU 참조 시험이다(Docs/Design/Renderer 40.5b절 VF2).
namespace rocks::test::volumetric_fog_tests_file {

constexpr double FogTolerance = 1.0e-6;

render::RenderHeightFogDesc UniformFog(double density) noexcept {
    render::RenderHeightFogDesc fog;
    fog.present = true;
    fog.volumetricFog = true;
    fog.density[0] = static_cast<float>(density);
    fog.heightFalloff[0] = 0.0f;
    fog.volumetricFogDistance = 3000.0f;
    return fog;
}

render::RenderView TestView() noexcept {
    render::RenderView view;
    view.renderSize = IntVec2(256, 128);
    view.nearPlane = 10.0;
    return view;
}

// 꺼진 조건(안개 없음·볼륨 끔·거리 0·설정 끔)은 그리지 않고, 켜면 격자·근평면 = max(view 근평면,
// 시작 거리)다.
TEST(VolumetricFog_ViewEnable) {
    const render::VolumetricFogSettings settings;
    render::RenderHeightFogDesc fog = UniformFog(1.0e-5);
    const render::RenderView view = TestView();
    const render::VolumetricFogView volume = render::ComputeVolumetricFogView(fog, settings, view);
    REQUIRE(volume.enabled);
    CHECK(volume.grid.x == 16 && volume.grid.y == 8 && volume.grid.z == 64);
    CHECK(volume.nearPlane == 10.0 && volume.farPlane == 3000.0);
    fog.volumetricFogStartDistance = 200.0f;
    CHECK(render::ComputeVolumetricFogView(fog, settings, view).nearPlane == 200.0);
    fog.volumetricFog = false;
    CHECK(!render::ComputeVolumetricFogView(fog, settings, view).enabled);
    fog.volumetricFog = true;
    fog.volumetricFogDistance = 0.0f;
    CHECK(!render::ComputeVolumetricFogView(fog, settings, view).enabled);
    render::VolumetricFogSettings off;
    off.enabled = false;
    CHECK(!render::ComputeVolumetricFogView(UniformFog(1.0e-5), off, view).enabled);

    // 상수: 적용 표지, 격자, 원평면, g, sky 배율이다.
    render::HeightFogConstants constants{};
    render::ApplyVolumetricFogConstants(
        UniformFog(1.0e-5), settings,
        render::ComputeVolumetricFogView(UniformFog(1.0e-5), settings, view), 0.5f, constants);
    CHECK(constants.volumetricFogControls.x == 1.0f && constants.volumetricFogControls.w == 0.5f);
    CHECK(constants.volumetricFogGridSize.x == 16 && constants.volumetricFogGridSize.w == 16);
    CHECK(constants.volumetricFogGridZParams.w == 3000.0f);
    CHECK(constants.volumetricFogEmissive.w == 0.2f);
}

// HG 위상: g = 0이면 1/(4π), 앞쪽(빛을 향해 봄 — cos = dot(L, −V) = −1)이 g > 0에서 가장 밝다.
TEST(VolumetricFog_Phase) {
    const double isotropic = 1.0 / (4.0 * 3.14159265358979323846);
    CHECK(math::Abs(render::VolumetricFogPhase(0.0, 0.3) - isotropic) <= FogTolerance);
    CHECK(render::VolumetricFogPhase(0.5, -1.0) > render::VolumetricFogPhase(0.5, 1.0));
    CHECK(math::Abs(render::VolumetricFogPhase(0.5, -1.0) -
                    0.75 / (4.0 * 3.14159265358979323846 * 0.125)) <= 1.0e-9);
}

// 균일 밀도 열은 해석 해와 같다: L = 색·위상·(1 − T), T = exp(−σ·D), σ = 밀도 × 0.5, D = 첫 slice
// 앞면 → 마지막 froxel 중심 거리.
TEST(VolumetricFog_UniformColumnMatchesAnalytic) {
    const double density = 2.0e-4;
    const render::RenderHeightFogDesc fog = UniformFog(density);
    const render::VolumetricFogSettings settings;
    const render::VolumetricFogView volume =
        render::ComputeVolumetricFogView(fog, settings, TestView());
    REQUIRE(volume.enabled);
    render::VolumetricFogColumnInputs inputs;
    inputs.rayDirection = Vec3d(1.0, 0.0, 0.0);
    inputs.cosToForward = 1.0;
    inputs.lightColor = Vec3d(2.0, 2.0, 2.0);
    inputs.toLight = Vec3d(0.0, 0.0, 1.0);
    const Vec4d column = render::EvaluateVolumetricFogColumn(fog, volume, inputs);
    const double sigma = density * 0.5;
    const double distance =
        render::VolumetricFogDepthFromZSlice(volume.grid.z - 0.5, volume.zParams) -
        render::VolumetricFogDepthFromZSlice(0.0, volume.zParams);
    const double transmittance = platform::PlatformMath::Exp(-sigma * distance);
    const double phase = render::VolumetricFogPhase(0.2, 0.0);
    CHECK(math::Abs(column.w - transmittance) <= 1.0e-6);
    CHECK(math::Abs(column.x - 2.0 * phase * (1.0 - transmittance)) <= 1.0e-6);

    // 근접 fade(200 cm 역수)는 앞부분 기여를 줄인다.
    render::RenderHeightFogDesc faded = fog;
    faded.volumetricFogNearFadeInDistanceInv = 1.0f / 200.0f;
    const Vec4d fadedColumn = render::EvaluateVolumetricFogColumn(faded, volume, inputs);
    CHECK(fadedColumn.x < column.x && fadedColumn.w > column.w);
}

// 깊이 읽기: slice i 중심 깊이(좌표 i + 0.5)는 slice i 누적 값 그대로이고, 두 중심 사이는 선형
// 보간이며, 원평면 너머는 전체 열과 같다. 첫 중심보다 가까우면 slice 0 값이다.
TEST(VolumetricFog_ColumnAtDepthInterpolatesSlices) {
    const render::RenderHeightFogDesc fog = UniformFog(2.0e-4);
    const render::VolumetricFogView volume =
        render::ComputeVolumetricFogView(fog, render::VolumetricFogSettings{}, TestView());
    REQUIRE(volume.enabled);
    render::VolumetricFogColumnInputs inputs;
    inputs.rayDirection = Vec3d(1.0, 0.0, 0.0);
    inputs.lightColor = Vec3d(2.0, 2.0, 2.0);
    inputs.toLight = Vec3d(0.0, 0.0, 1.0);
    const auto at = [&](double slice) noexcept {
        return render::EvaluateVolumetricFogColumnAtDepth(
            fog, volume, inputs, render::VolumetricFogDepthFromZSlice(slice, volume.zParams));
    };

    const Vec4d full = render::EvaluateVolumetricFogColumn(fog, volume, inputs);
    const Vec4d beyond =
        render::EvaluateVolumetricFogColumnAtDepth(fog, volume, inputs, volume.farPlane * 4.0);
    CHECK(math::Abs(beyond.x - full.x) <= 1.0e-9 && math::Abs(beyond.w - full.w) <= 1.0e-9);
    const Vec4d third = at(3.5);
    const Vec4d fourth = at(4.5);
    const Vec4d middle = at(4.0);
    CHECK(third.x > 0.0 && fourth.x > third.x && fourth.w < third.w);
    CHECK(math::Abs(middle.x - (third.x + fourth.x) * 0.5) <= 1.0e-9);
    CHECK(math::Abs(middle.w - (third.w + fourth.w) * 0.5) <= 1.0e-9);
    const Vec4d first = at(0.5);
    const Vec4d closest = render::EvaluateVolumetricFogColumnAtDepth(fog, volume, inputs, 0.0);
    CHECK(math::Abs(closest.x - first.x) <= 1.0e-12 && math::Abs(closest.w - first.w) <= 1.0e-12);
}

} // namespace rocks::test::volumetric_fog_tests_file
