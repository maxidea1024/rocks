#include <Base/InitializerList.h>
#include <Core/Containers/Array.h>
#include <Core/Math/MathUtility.h>
#include <Platform/PlatformMath.h>
#include <Core/Memory/SystemAllocator.h>
#include <Renderer/LocalFogVolume.h>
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

// 시험의 격자다. 제품의 기본값이 바뀌어도 칸 수는 그대로다.
render::VolumetricFogSettings GridSettings() noexcept {
    render::VolumetricFogSettings settings;
    settings.gridPixelSize = 16;
    settings.gridSizeZ = 64;
    return settings;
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
    const render::VolumetricFogSettings settings = GridSettings();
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
    render::VolumetricFogSettings off = GridSettings();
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
    const render::VolumetricFogSettings settings = GridSettings();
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

// sky 항(40.5b절 VF2r): 광원 없이 sky 산란광만 있는 균일 열은 해석 해 skyLighting × (1 − e^(−σt·d))
// (albedo 1 — 위상 없음)와 같다.
TEST(VolumetricFog_SkyLightingColumnMatchesAnalytic) {
    const double density = 2.0e-4;
    const render::RenderHeightFogDesc fog = UniformFog(density);
    const render::VolumetricFogSettings settings = GridSettings();
    const render::VolumetricFogView volume =
        render::ComputeVolumetricFogView(fog, settings, TestView());
    REQUIRE(volume.enabled);
    render::VolumetricFogColumnInputs inputs;
    inputs.rayDirection = Vec3d(1.0, 0.0, 0.0);
    inputs.cosToForward = 1.0;
    inputs.toLight = Vec3d(0.0, 0.0, 1.0);
    inputs.skyLighting = Vec3d(0.5, 1.0, 1.5);
    inputs.emissive = false;
    const Vec4d column = render::EvaluateVolumetricFogColumn(fog, volume, inputs);
    const double sigma = density * 0.5;
    const double distance =
        render::VolumetricFogDepthFromZSlice(volume.grid.z - 0.5, volume.zParams) -
        render::VolumetricFogDepthFromZSlice(0.0, volume.zParams);
    const double covered = 1.0 - platform::PlatformMath::Exp(-sigma * distance);
    CHECK(math::Abs(column.w - (1.0 - covered)) <= FogTolerance);
    CHECK(math::Abs(column.x - 0.5 * covered) <= FogTolerance);
    CHECK(math::Abs(column.y - 1.0 * covered) <= FogTolerance);
    CHECK(math::Abs(column.z - 1.5 * covered) <= FogTolerance);
}

// 구운 산란광의 위상(30.7.3절 RL16): 한 방향에서 오는 빛의 SH 계수를 넣으면 g가 양일 때 그 빛을
// 바라보는 쪽이 가장 밝고, 두 band의 합(band 0 + g × band 1 × cos)과 같다. UE의 부호는 x·y축에서
// 어긋난다.
TEST(VolumetricFog_BakedPhaseFollowsTheLight) {
    constexpr double Band0 = 0.282095;
    constexpr double Band1 = 0.488603;
    constexpr double Distribution = 0.3;
    const Vec3d axes[] = {Vec3d(1.0, 0.0, 0.0), Vec3d(0.0, 1.0, 0.0), Vec3d(0.0, 0.0, 1.0),
                          Vec3d(-0.48, 0.6, -0.64)};
    for (const Vec3d& toLight : axes) {
        const float value[] = {static_cast<float>(Band0), static_cast<float>(-Band1 * toLight.y),
                               static_cast<float>(Band1 * toLight.z),
                               static_cast<float>(-Band1 * toLight.x)};
        const Vec3 coefficients[] = {
            Vec3(value[0], 2.0f * value[0], 0.0f), Vec3(value[1], 2.0f * value[1], 0.0f),
            Vec3(value[2], 2.0f * value[2], 0.0f), Vec3(value[3], 2.0f * value[3], 0.0f)};
        const auto lightAlong = [&](const Vec3d& direction) noexcept {
            return render::EvaluateVolumetricFogBakedLight(coefficients, Distribution, direction,
                                                           2.0);
        };
        const Vec3d toward = lightAlong(toLight);
        const Vec3d away = lightAlong(-toLight);
        const double pi = math::Pi<double>;
        CHECK(math::Abs(toward.x - (Band0 + Distribution * Band1) * 2.0 / pi) <= FogTolerance);
        CHECK(math::Abs(away.x - (Band0 - Distribution * Band1) * 2.0 / pi) <= FogTolerance);
        CHECK(math::Abs(toward.y - 2.0 * toward.x) <= FogTolerance);
        CHECK(toward.z == 0.0);
    }

    // 음수가 되는 방향은 0에서 자른다.
    const Vec3 backward[] = {Vec3(0.1f, 0.1f, 0.1f), Vec3(), Vec3(1.0f, 1.0f, 1.0f), Vec3()};
    CHECK(render::EvaluateVolumetricFogBakedLight(backward, 0.9, Vec3d(0.0, 0.0, -1.0), 1.0).x ==
          0.0);
}

// 볼륨 라이트맵 상수(30.7.3절): 볼륨이 없으면 배율과 가림 스위치가 0이고, 있으면 안개의 배율을
// 그대로 두며 가림은 그림자를 드리우는 Stationary sky light일 때만 켠다.
TEST(VolumetricFog_VolumeLightmapConstants) {
    render::RenderHeightFogDesc fog = UniformFog(1.0e-5);
    fog.volumetricFogStaticLightingScatteringIntensity = 1.5f;
    const render::VolumetricFogSettings settings = GridSettings();
    const render::VolumetricFogView volume =
        render::ComputeVolumetricFogView(fog, settings, TestView());
    render::HeightFogConstants constants{};
    render::ApplyVolumetricFogConstants(fog, settings, volume, 1.0f, constants);
    const float bias = constants.volumetricFogLighting.x;
    using Sky = render::RenderSkyLightDiffuse;
    struct SkyCase {
        Sky diffuse;
        bool isStationary;
    };
    const SkyCase skies[] = {{Sky::Dynamic, false},
                             {Sky::Baked, false},
                             {Sky::BakedInLightmap, true},
                             {Sky::OccludedInLightmap, true}};
    for (const SkyCase& sky : skies) {
        for (const bool castsShadows : {false, true}) {
            render::ApplyVolumetricFogVolumeLightmap(true, sky.diffuse, castsShadows, constants);
            CHECK(constants.volumetricFogLighting.z == 1.5f);
            CHECK(constants.volumetricFogLighting.w ==
                  (sky.isStationary && castsShadows ? 1.0f : 0.0f));
        }
    }

    render::ApplyVolumetricFogVolumeLightmap(false, Sky::OccludedInLightmap, true, constants);
    CHECK(constants.volumetricFogLighting.z == 0.0f && constants.volumetricFogLighting.w == 0.0f);
    CHECK(constants.volumetricFogLighting.x == bias);
}

// 구운 셀 값(30.7.3절): 구운 빛은 sky 산란광과 같은 자리에 더하고, 두 가림은 sky와 광원에만
// 곱한다. 목록보다 뒤의 slice는 기본값이다.
TEST(VolumetricFog_BakedCellsLightTheColumn) {
    const render::RenderHeightFogDesc fog = UniformFog(2.0e-4);
    const render::VolumetricFogSettings settings = GridSettings();
    const render::VolumetricFogView volume =
        render::ComputeVolumetricFogView(fog, settings, TestView());
    REQUIRE(volume.enabled);
    render::VolumetricFogColumnInputs inputs;
    inputs.rayDirection = Vec3d(1.0, 0.0, 0.0);
    inputs.cosToForward = 1.0;
    inputs.toLight = Vec3d(0.0, 0.0, 1.0);
    inputs.skyLighting = Vec3d(0.5, 1.0, 1.5);
    const Vec4d sky = render::EvaluateVolumetricFogColumn(fog, volume, inputs);

    SystemAllocator allocator;
    Array<render::VolumetricFogBakedCell> cells(allocator);
    REQUIRE(cells.TryResize(static_cast<usize>(volume.grid.z)).IsOk());
    for (render::VolumetricFogBakedCell& cell : cells) {
        cell.light = Vec3d(0.25, 0.5, 0.75);
        cell.skyVisibility = 0.5;
        cell.sunVisibility = 0.0;
    }

    inputs.lightColor = Vec3d(4.0, 4.0, 4.0);
    inputs.bakedCells = cells.View();
    const Vec4d baked = render::EvaluateVolumetricFogColumn(fog, volume, inputs);
    CHECK(math::Abs(baked.x - sky.x) <= FogTolerance);
    CHECK(math::Abs(baked.y - sky.y) <= FogTolerance);
    CHECK(math::Abs(baked.z - sky.z) <= FogTolerance);
    CHECK(baked.w == sky.w);

    inputs.bakedCells = cells.View().Left(1);
    CHECK(render::EvaluateVolumetricFogColumn(fog, volume, inputs).x > baked.x);
}

// Volume 머티리얼 입자의 구(53.13d절 FU13d): 열 전체를 덮는 구는 균일 매질의 해석 해와 같고, 열을
// 벗어난 구는 더하지 않는다. 열을 지나는 구는 가운데보다 중심에서 벗어난 열에 적게 더한다.
TEST(VolumetricFog_VolumeSphereColumn) {
    const render::RenderHeightFogDesc fog = UniformFog(0.0);
    const render::VolumetricFogSettings settings = GridSettings();
    const render::VolumetricFogView volume =
        render::ComputeVolumetricFogView(fog, settings, TestView());
    REQUIRE(volume.enabled);
    render::VolumetricFogVolumeSphere sphere;
    sphere.radius = 1.0e6;
    sphere.albedo = Vec3d(1.0, 0.5, 0.0);
    sphere.extinction = 1.0e-4;
    render::VolumetricFogColumnInputs inputs;
    inputs.rayDirection = Vec3d(1.0, 0.0, 0.0);
    inputs.cosToForward = 1.0;
    inputs.toLight = Vec3d(0.0, 0.0, 1.0);
    inputs.skyLighting = Vec3d(1.0, 1.0, 1.0);
    inputs.volumeSpheres = Span<const render::VolumetricFogVolumeSphere>(&sphere, 1);
    const Vec4d column = render::EvaluateVolumetricFogColumn(fog, volume, inputs);
    const double distance =
        render::VolumetricFogDepthFromZSlice(volume.grid.z - 0.5, volume.zParams) -
        render::VolumetricFogDepthFromZSlice(0.0, volume.zParams);
    const double covered = 1.0 - platform::PlatformMath::Exp(-sphere.extinction * distance);
    CHECK(math::Abs(column.w - (1.0 - covered)) <= FogTolerance);
    CHECK(math::Abs(column.x - covered) <= FogTolerance);
    CHECK(math::Abs(column.y - 0.5 * covered) <= FogTolerance);
    CHECK(math::Abs(column.z) <= FogTolerance);

    sphere.radius = 400.0;
    sphere.center = Vec3d(1500.0, 0.0, 0.0);
    const Vec4d center = render::EvaluateVolumetricFogColumn(fog, volume, inputs);
    CHECK(center.w > column.w && center.w < 1.0);
    sphere.center = Vec3d(1500.0, 300.0, 0.0);
    const Vec4d offCenter = render::EvaluateVolumetricFogColumn(fog, volume, inputs);
    CHECK(offCenter.w > center.w && offCenter.w < 1.0);
    sphere.center = Vec3d(1500.0, 500.0, 0.0);
    CHECK(render::EvaluateVolumetricFogColumn(fog, volume, inputs).w == 1.0);
}

// 지역 안개 볼륨 주입(40.5f절 LFV2): height fog 밀도 0, 열 전체를 덮는 큰 볼륨(최대 밀도로 잘려
// 균일 σ)만 있는 열은 해석 해 2·위상·(1 − e^(−σ·d))와 같다. 주입이 꺼지면 열은 비어 있다.
TEST(VolumetricFog_LocalFogVolumeColumnMatchesAnalytic) {
    SystemAllocator allocator;
    const render::RenderHeightFogDesc fog = UniformFog(0.0);
    const render::VolumetricFogSettings settings = GridSettings();
    const render::VolumetricFogView volume =
        render::ComputeVolumetricFogView(fog, settings, TestView());
    REQUIRE(volume.enabled);
    render::LocalFogVolumeView local(allocator);
    render::LocalFogVolumeInstance instance;
    instance.radius = 1.0e6;
    instance.axisX = Vec3d(1.0, 0.0, 0.0);
    instance.axisY = Vec3d(0.0, 1.0, 0.0);
    instance.axisZ = Vec3d(0.0, 0.0, 1.0);
    instance.radialExtinction = 100.0;
    instance.heightExtinction = 1.0;
    instance.heightFalloff = 1.0;
    instance.albedo = Vec3d(1.0, 1.0, 1.0);
    instance.emissive = Vec3d(1.0, 0.0, 0.0);
    REQUIRE(local.instances.TryPushBack(instance));
    local.globalStartDistance = 0.0f;
    local.maxDensityIntoVolumetricFog = 1.0e-4f;
    local.intoVolumetricFog = true;
    render::VolumetricFogColumnInputs inputs;
    inputs.rayDirection = Vec3d(1.0, 0.0, 0.0);
    inputs.cosToForward = 1.0;
    inputs.lightColor = Vec3d(2.0, 2.0, 2.0);
    inputs.toLight = Vec3d(0.0, 0.0, 1.0);
    inputs.emissive = false;
    inputs.localFogVolumes = &local;
    const Vec4d column = render::EvaluateVolumetricFogColumn(fog, volume, inputs);
    const double sigma = static_cast<double>(local.maxDensityIntoVolumetricFog);
    const double distance =
        render::VolumetricFogDepthFromZSlice(volume.grid.z - 0.5, volume.zParams) -
        render::VolumetricFogDepthFromZSlice(0.0, volume.zParams);
    const double transmittance = platform::PlatformMath::Exp(-sigma * distance);
    const double phase = render::VolumetricFogPhase(0.2, 0.0);
    CHECK(math::Abs(column.w - transmittance) <= FogTolerance);
    CHECK(math::Abs(column.x - 2.0 * phase * (1.0 - transmittance)) <= FogTolerance);
    // 발광 켬이면 볼륨 발광(σ·발광)이 더해져 빨강만 밝아진다.
    inputs.emissive = true;
    const Vec4d glowing = render::EvaluateVolumetricFogColumn(fog, volume, inputs);
    CHECK(glowing.x > column.x && math::Abs(glowing.y - column.y) <= FogTolerance);
    local.intoVolumetricFog = false;
    const Vec4d empty = render::EvaluateVolumetricFogColumn(fog, volume, inputs);
    CHECK(empty.w == 1.0 && empty.x == 0.0);
}

// 깊이 읽기: slice i 중심 깊이(좌표 i + 0.5)는 slice i 누적 값 그대로이고, 두 중심 사이는 선형
// 보간이며, 원평면 너머는 전체 열과 같다. 첫 중심보다 가까우면 slice 0 값이다.
TEST(VolumetricFog_ColumnAtDepthInterpolatesSlices) {
    const render::RenderHeightFogDesc fog = UniformFog(2.0e-4);
    const render::VolumetricFogView volume =
        render::ComputeVolumetricFogView(fog, GridSettings(), TestView());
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

bool NearVector(const Vec3d& actual, const Vec3d& expected) noexcept {
    return math::Abs(actual.x - expected.x) <= FogTolerance &&
           math::Abs(actual.y - expected.y) <= FogTolerance &&
           math::Abs(actual.z - expected.z) <= FogTolerance;
}

// jitter(40.5c절 VF3 — UE VolumetricFogTemporalRandom): Halton((frame − i) & 1023, 2·3·5), 끄면 셀
// 중심.
TEST(VolumetricFog_JitterOffsetHalton) {
    CHECK(NearVector(render::VolumetricFogJitterOffset(1, 0, true), Vec3d(0.5, 1.0 / 3.0, 0.2)));
    CHECK(NearVector(render::VolumetricFogJitterOffset(0, 0, true), Vec3d(0.0, 0.0, 0.0)));
    CHECK(NearVector(render::VolumetricFogJitterOffset(2, 0, true), Vec3d(0.25, 2.0 / 3.0, 0.4)));
    // 1023 순환과 표본 번호(이전 프레임 값).
    CHECK(NearVector(render::VolumetricFogJitterOffset(1025, 0, true),
                     render::VolumetricFogJitterOffset(1, 0, true)));
    CHECK(NearVector(render::VolumetricFogJitterOffset(5, 3, true),
                     render::VolumetricFogJitterOffset(2, 0, true)));
    CHECK(NearVector(render::VolumetricFogJitterOffset(0, 1, true),
                     render::VolumetricFogJitterOffset(1023, 0, true)));
    CHECK(NearVector(render::VolumetricFogJitterOffset(7, 2, false), Vec3d(0.5, 0.5, 0.5)));
}

// history 사용(UE bTemporalHistoryIsValid): 설정·볼륨·reset·있음·격자·Z 분포가 모두 맞아야 한다.
TEST(VolumetricFog_HistoryUsable) {
    const render::VolumetricFogSettings settings = GridSettings();
    const render::VolumetricFogView volume =
        render::ComputeVolumetricFogView(UniformFog(1.0e-5), settings, TestView());
    REQUIRE(volume.enabled);
    render::VolumetricFogHistoryState history;
    history.present = true;
    history.grid = volume.grid;
    history.zParams = volume.zParams;
    CHECK(render::VolumetricFogHistoryUsable(settings, volume, false, history));
    CHECK(!render::VolumetricFogHistoryUsable(settings, volume, true, history));
    render::VolumetricFogSettings noTemporal = GridSettings();
    noTemporal.temporalReprojection = false;
    CHECK(!render::VolumetricFogHistoryUsable(noTemporal, volume, false, history));
    render::VolumetricFogHistoryState other = history;
    other.present = false;
    CHECK(!render::VolumetricFogHistoryUsable(settings, volume, false, other));
    other = history;
    other.grid.x += 1;
    CHECK(!render::VolumetricFogHistoryUsable(settings, volume, false, other));
    other = history;
    other.zParams.y += 0.25;
    CHECK(!render::VolumetricFogHistoryUsable(settings, volume, false, other));
    render::VolumetricFogView disabled = volume;
    disabled.enabled = false;
    CHECK(!render::VolumetricFogHistoryUsable(settings, disabled, false, history));
}

// 시간 상수: frame·supersample(snap)·표지·history 가중치(쓰지 않으면 0)·노출 비·깊이 제약·덮음 비.
TEST(VolumetricFog_TemporalConstants) {
    const render::VolumetricFogSettings settings = GridSettings();
    render::RenderView view = TestView();
    view.frameIndex = 7;
    view.preExposure = 2.0f;
    const render::VolumetricFogView volume =
        render::ComputeVolumetricFogView(UniformFog(1.0e-5), settings, view);
    REQUIRE(volume.enabled);
    render::HeightFogConstants constants{};
    render::ApplyVolumetricFogTemporalConstants(settings, volume, view, true, 4.0f, true,
                                                constants);
    CHECK(constants.volumetricFogTemporal.x == 7 && constants.volumetricFogTemporal.y == 4);
    CHECK(constants.volumetricFogTemporal.z ==
          (render::VolumetricFogFlagJitter | render::VolumetricFogFlagTemporal |
           render::VolumetricFogFlagConservativeDepth |
           render::VolumetricFogFlagPrevConservativeDepth));
    CHECK(constants.volumetricFogHistory.x == settings.historyWeight);
    CHECK(constants.volumetricFogHistory.y == 0.5f);
    CHECK(constants.volumetricFogHistory.z == render::VolumetricFogGridCenterOffsetFromDepth);
    CHECK(constants.volumetricFogHistory.w == render::VolumetricFogDepthOffsetThreshold);
    // 256×128 render, 16 px 격자 16×8 — 덮음 비 1.
    CHECK(constants.volumetricFogHistoryUv.x == 1.0f && constants.volumetricFogHistoryUv.y == 1.0f);

    // history를 쓰지 않으면 가중치 0(그 셀은 supersample)이고 이전 보수 깊이 표지가 없다.
    render::ApplyVolumetricFogTemporalConstants(settings, volume, view, false, 4.0f, true,
                                                constants);
    CHECK(constants.volumetricFogHistory.x == 0.0f && constants.volumetricFogHistory.y == 1.0f);
    CHECK((constants.volumetricFogTemporal.z & render::VolumetricFogFlagPrevConservativeDepth) ==
          0);

    // 시간 재투영을 끄면 jitter·supersample도 없다(UE와 같다).
    render::VolumetricFogSettings noTemporal = GridSettings();
    noTemporal.temporalReprojection = false;
    noTemporal.conservativeDepth = false;
    render::ApplyVolumetricFogTemporalConstants(noTemporal, volume, view, false, 1.0f, false,
                                                constants);
    CHECK(constants.volumetricFogTemporal.y == 1 && constants.volumetricFogTemporal.z == 0);
}

// 깊이 제약·적분 결과 필터 설정(43.5g절 BW6a — UE 기본값): 기본 0.5·1·0, 시간 상수가 설정 값을
// 싣고(history.zw, temporal.w), 품질은 2로 자른다.
TEST(VolumetricFog_FilteringSettingsReachConstants) {
    render::VolumetricFogSettings settings;
    CHECK(settings.gridCenterOffsetFromDepth == 0.5f &&
          settings.offsetThresholdToAcceptDepthOffset == 1.0f && settings.filteringQuality == 0);
    settings.gridCenterOffsetFromDepth = 0.25f;
    settings.offsetThresholdToAcceptDepthOffset = 1.5f;
    settings.filteringQuality = 1;
    render::RenderView view = TestView();
    const render::VolumetricFogView volume =
        render::ComputeVolumetricFogView(UniformFog(1.0e-5), settings, view);
    REQUIRE(volume.enabled);
    render::HeightFogConstants constants{};
    render::ApplyVolumetricFogTemporalConstants(settings, volume, view, false, 1.0f, false,
                                                constants);
    CHECK(constants.volumetricFogHistory.z == 0.25f && constants.volumetricFogHistory.w == 1.5f);
    CHECK(constants.volumetricFogTemporal.w == 1);
    settings.filteringQuality = 7;
    render::ApplyVolumetricFogTemporalConstants(settings, volume, view, false, 1.0f, false,
                                                constants);
    CHECK(constants.volumetricFogTemporal.w == render::VolumetricFogMaxFilteringQuality);
}

// 깊이 제약(UE ApplyDepthConstraintsToOffset): 표본 10.5, 장면 깊이 slice 9.8(− 0.5 = 9.3 —
// 차 1.2)은 문턱 1이면 그대로, 1.5면 −0.7로 당긴다. 앞에 있는 표본·offset 음수는 그대로다.
TEST(VolumetricFog_DepthConstraintThreshold) {
    render::VolumetricFogSettings settings;
    CHECK(render::VolumetricFogConstrainDepthOffset(settings, 10.0, 0.5, 9.8) == 0.5);
    settings.offsetThresholdToAcceptDepthOffset = 1.5f;
    CHECK(math::Abs(render::VolumetricFogConstrainDepthOffset(settings, 10.0, 0.5, 9.8) + 0.7) <
          1e-9);
    CHECK(render::VolumetricFogConstrainDepthOffset(settings, 10.0, 0.5, 12.0) == 0.5);
    settings.gridCenterOffsetFromDepth = -1.0f;
    CHECK(render::VolumetricFogConstrainDepthOffset(settings, 10.0, 0.5, 9.8) == 0.5);
}

// 적분 볼륨 필터 참조(UE SampleVolumetricFogFiltered): 균일 볼륨은 품질마다 그대로(가중 합 1), x
// 선형 경사는 안쪽에서 세 품질 모두 경사 그대로(3차 B-스플라인은 1차식을 보존), z 경사는 품질 1이
// 삼선형과 같고(h0.z = uvw.z, z 필터 없음) 품질 2는 다르다(UE z 특이점).
TEST(VolumetricFog_FilteredSampleReference) {
    const IntVec3 grid(8, 8, 8);
    Vec4d uniform[512];
    Vec4d rampX[512];
    Vec4d rampZ[512];
    for (int32 z = 0; z < 8; ++z) {
        for (int32 y = 0; y < 8; ++y) {
            for (int32 x = 0; x < 8; ++x) {
                const usize index = (static_cast<usize>(z) * 8 + y) * 8 + x;
                uniform[index] = Vec4d(0.25, 0.5, 0.75, 0.6);
                rampX[index] = Vec4d(x, 0.0, 0.0, 1.0);
                rampZ[index] = Vec4d(z, 0.0, 0.0, 1.0);
            }
        }
    }

    const Vec3d uvw(0.43, 0.52, 0.47);
    for (uint32 quality = 0; quality <= render::VolumetricFogMaxFilteringQuality; ++quality) {
        const Vec4d flat = render::SampleVolumetricFogFilteredReference(
            Span<const Vec4d>(uniform, 512), grid, uvw, 1.0, 1.0, quality);
        CHECK(math::Abs(flat.x - 0.25) < 1e-12 && math::Abs(flat.y - 0.5) < 1e-12 &&
              math::Abs(flat.z - 0.75) < 1e-12 && math::Abs(flat.w - 0.6) < 1e-12);
        const Vec4d ramp = render::SampleVolumetricFogFilteredReference(
            Span<const Vec4d>(rampX, 512), grid, uvw, 1.0, 1.0, quality);
        CHECK(math::Abs(ramp.x - (uvw.x * 8.0 - 0.5)) < 1e-9);
    }

    const Vec4d trilinear = render::SampleVolumetricFogFilteredReference(
        Span<const Vec4d>(rampZ, 512), grid, uvw, 1.0, 1.0, 0);
    const Vec4d bicubic = render::SampleVolumetricFogFilteredReference(
        Span<const Vec4d>(rampZ, 512), grid, uvw, 1.0, 1.0, 1);
    const Vec4d tricubic = render::SampleVolumetricFogFilteredReference(
        Span<const Vec4d>(rampZ, 512), grid, uvw, 1.0, 1.0, 2);
    CHECK(math::Abs(trilinear.x - (uvw.z * 8.0 - 0.5)) < 1e-9);
    CHECK(math::Abs(bicubic.x - trilinear.x) < 1e-9);
    CHECK(math::Abs(tricubic.x - trilinear.x) > 1e-3);
}

} // namespace rocks::test::volumetric_fog_tests_file
