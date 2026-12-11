#include <Core/Math/MathUtility.h>
#include <Core/Memory/SystemAllocator.h>
#include <Platform/PlatformMath.h>
#include <Renderer/HeightFog.h>
#include <Renderer/Renderer.h>
#include <TestSupport/Test.h>

// RS5a height fog CPU 참조 시험이다(Docs/Design/Renderer 28.2절 — UE InitFogConstants·
// GetExponentialHeightFog). 기대값은 닫힌 식으로 손 계산한다: 층 높이의 수평 광선은 투과율
// 2^(−밀도 × ln2 × 길이)(UE line integral의 f → 0 극한 ln2), 수직 광선은 2^(−밀도 × (1 − 2^(−f·L))
// / f)다.
using namespace rocks;

namespace height_fog_tests_file {

namespace {

constexpr double FogHeight = 100.0;
constexpr float Density = 0.001f;
constexpr float Falloff = 0.0002f;
constexpr double Tolerance = 1.0e-5;

render::RenderHeightFogDesc OneLayer() noexcept {
    render::RenderHeightFogDesc fog;
    fog.present = true;
    fog.density[0] = Density;
    fog.heightFalloff[0] = Falloff;
    fog.height[0] = FogHeight;
    fog.height[1] = FogHeight;
    fog.inscatteringColor = Vec3d(0.5, 0.25, 1.0);
    fog.directionalInscatteringColor = Vec3d(0.2, 0.4, 0.6);
    fog.directionalInscatteringStartDistance = 0.0f;
    return fog;
}

// 층 높이 수평 광선의 투과율 2^(−밀도·길이 × ln2)다(인자는 −밀도·길이).
double LevelTransmittance(double value) noexcept {
    return platform::PlatformMath::Pow(2.0, value * platform::PlatformMath::Log(2.0));
}

bool Near(double actual, double expected, double tolerance = Tolerance) noexcept {
    return math::Abs(actual - expected) <= tolerance * math::Max(1.0, math::Abs(expected));
}

} // namespace

// 시험 1: 안개가 없으면 방향성 두 w만 −1인 0 상수(UE 더미 — 투과율 1·색 0, 방향성 분기 닫힘), 한 층
// 수평 광선은 2^(−밀도 × ln2 × 길이)이고 색은 inscattering × (1 − T)다.
TEST(HeightFog_HorizontalRay) {
    const render::RenderHeightFogDesc absent;
    const render::HeightFogConstants none = render::ComputeHeightFogConstants(absent, 0.0, nullptr);
    CHECK(none.exponentialFogParameters.x == 0.0f && none.exponentialFogColorParameter.w == 0.0f);
    CHECK(none.inscatteringLightDirection.w == render::HeightFogNoDirectionalInscattering);
    CHECK(none.directionalInscatteringColor.w == render::HeightFogNoDirectionalExponent);
    const render::HeightFogConstants dummy = render::NoHeightFogConstants();
    CHECK(dummy.inscatteringLightDirection.w == render::HeightFogNoDirectionalInscattering &&
          dummy.directionalInscatteringColor.w == render::HeightFogNoDirectionalExponent &&
          dummy.exponentialFogParameters2.x == 0.0f && dummy.fogDistances.z == 0.0f);
    // view 결과·sky 프레임의 안개 상수 기본값도 더미다(직접 만든 결과가 NaN을 내지 않게).
    SystemAllocator allocator;
    const render::RenderViewResult result(allocator);
    const render::SkyLightFrame skyFrame;
    CHECK(result.fogConstants.inscatteringLightDirection.w ==
              render::HeightFogNoDirectionalInscattering &&
          skyFrame.fogConstants.directionalInscatteringColor.w ==
              render::HeightFogNoDirectionalExponent);
    const render::HeightFogSample clear = render::EvaluateHeightFog(dummy, Vec3d(1000.0, 0.0, 0.0));
    CHECK(clear.transmittance == 1.0 && clear.color.x == 0.0 && clear.color.y == 0.0 &&
          clear.color.z == 0.0);

    const render::RenderHeightFogDesc fog = OneLayer();
    const render::HeightFogConstants constants =
        render::ComputeHeightFogConstants(fog, FogHeight, nullptr);
    CHECK(Near(constants.exponentialFogParameters.x, Density));
    CHECK(Near(constants.exponentialFogParameters.z, FogHeight + 65536.0));
    CHECK(constants.inscatteringLightDirection.w == render::HeightFogNoDirectionalInscattering);
    const render::HeightFogSample sample =
        render::EvaluateHeightFog(constants, Vec3d(1000.0, 0.0, 0.0));
    const double expected = LevelTransmittance(-static_cast<double>(Density) * 1000.0);
    CHECK(Near(sample.transmittance, expected));
    CHECK(Near(sample.color.x, 0.5 * (1.0 - expected)));
    CHECK(Near(sample.color.z, 1.0 * (1.0 - expected)));
}

// 시험 2: 위로 가는 수직 광선은 밀도 × (1 − 2^(−f·L)) / f 적분의 2^(−·)이고, 카메라가 층 위면 원점
// 접기 = 밀도 × 2^(−f × (카메라 − 층))이다.
TEST(HeightFog_VerticalRayAndCollapsedOrigin) {
    const render::RenderHeightFogDesc fog = OneLayer();
    const render::HeightFogConstants atHeight =
        render::ComputeHeightFogConstants(fog, FogHeight, nullptr);
    const double length = 1000.0;
    const double scaled = static_cast<double>(Falloff) * length;
    const double integral =
        Density * (1.0 - platform::PlatformMath::Pow(2.0, -scaled)) / scaled * length;
    const render::HeightFogSample up = render::EvaluateHeightFog(atHeight, Vec3d(0.0, 0.0, length));
    CHECK(Near(up.transmittance, platform::PlatformMath::Pow(2.0, -integral)));

    const double above = 5000.0;
    const render::HeightFogConstants high =
        render::ComputeHeightFogConstants(fog, FogHeight + above, nullptr);
    CHECK(Near(high.exponentialFogParameters.x,
               Density * platform::PlatformMath::Pow(2.0, -static_cast<double>(Falloff) * above)));
    // 관측 높이 상한(층 + 65536) 위의 카메라는 상한에서 접는다.
    const render::HeightFogConstants clamped =
        render::ComputeHeightFogConstants(fog, FogHeight + 100000.0, nullptr);
    CHECK(Near(clamped.exponentialFogParameters.x,
               Density * platform::PlatformMath::Pow(2.0, -static_cast<double>(Falloff) * 65536.0),
               1.0e-4));
}

// 시험 3: 시작 거리·끝 거리는 수평 길이를 줄이고, cutoff 밖은 안개가 없으며, 최대 불투명도는 투과율
// 하한이다.
TEST(HeightFog_DistancesAndOpacity) {
    render::RenderHeightFogDesc fog = OneLayer();
    fog.startDistance = 400.0f;
    const render::HeightFogConstants start =
        render::ComputeHeightFogConstants(fog, FogHeight, nullptr);
    CHECK(Near(render::EvaluateHeightFog(start, Vec3d(1000.0, 0.0, 0.0)).transmittance,
               LevelTransmittance(-static_cast<double>(Density) * 600.0)));

    fog = OneLayer();
    fog.endDistance = 500.0f;
    const render::HeightFogConstants end =
        render::ComputeHeightFogConstants(fog, FogHeight, nullptr);
    CHECK(Near(render::EvaluateHeightFog(end, Vec3d(1000.0, 0.0, 0.0)).transmittance,
               LevelTransmittance(-static_cast<double>(Density) * 500.0)));

    fog = OneLayer();
    fog.cutoffDistance = 800.0f;
    const render::HeightFogConstants cutoff =
        render::ComputeHeightFogConstants(fog, FogHeight, nullptr);
    const render::HeightFogSample beyond =
        render::EvaluateHeightFog(cutoff, Vec3d(1000.0, 0.0, 0.0));
    CHECK(beyond.transmittance == 1.0 && beyond.color.x == 0.0);
    CHECK(render::EvaluateHeightFog(cutoff, Vec3d(700.0, 0.0, 0.0)).transmittance < 1.0);

    fog = OneLayer();
    fog.maxOpacity = 0.6f;
    const render::HeightFogConstants capped =
        render::ComputeHeightFogConstants(fog, FogHeight, nullptr);
    CHECK(Near(render::EvaluateHeightFog(capped, Vec3d(100000.0, 0.0, 0.0)).transmittance, 0.4));
}

// 시험 4: 두 층은 밀도가 더해지고, 방향성 inscattering은 광원 쪽 광선에서 색 × 휘도 × (1 − T)다(옆
// 방향은 0).
TEST(HeightFog_SecondLayerAndDirectional) {
    render::RenderHeightFogDesc fog = OneLayer();
    fog.density[1] = 0.0005f;
    fog.heightFalloff[1] = Falloff;
    const render::HeightFogConstants two =
        render::ComputeHeightFogConstants(fog, FogHeight, nullptr);
    CHECK(Near(render::EvaluateHeightFog(two, Vec3d(1000.0, 0.0, 0.0)).transmittance,
               LevelTransmittance(-(static_cast<double>(Density) + 0.0005) * 1000.0)));

    fog = OneLayer();
    render::RenderLightDesc sun;
    sun.kind = render::RenderLightKind::Directional;
    sun.direction = Vec3d(1.0, 0.0, 0.0);
    sun.color = Vec3d(10.0, 10.0, 10.0);
    const render::HeightFogConstants lit = render::ComputeHeightFogConstants(fog, FogHeight, &sun);
    CHECK(Near(lit.directionalInscatteringColor.x, 0.2 * 10.0));
    CHECK(lit.inscatteringLightDirection.w == 0.0f);
    const double transmittance = LevelTransmittance(-static_cast<double>(Density) * 1000.0);
    const render::HeightFogSample toward = render::EvaluateHeightFog(lit, Vec3d(1000.0, 0.0, 0.0));
    CHECK(Near(toward.color.y, 0.25 * (1.0 - transmittance) + 4.0 * (1.0 - transmittance)));
    const render::HeightFogSample side = render::EvaluateHeightFog(lit, Vec3d(0.0, 1000.0, 0.0));
    CHECK(Near(side.color.y, 0.25 * (1.0 - transmittance)));
}

} // namespace height_fog_tests_file
