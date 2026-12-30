#include <Core/Math/MathUtility.h>
#include <MaterialSchema/SubsurfaceProfileMath.h>
#include <TestSupport/Test.h>

// subsurface profile 식 시험이다(Docs/Design/Renderer 32.6.5절 RS9b1a): Burley 식·falloff 근사·두
// 업그레이드· 기본 skin(행 0)이 golden과 같고, 설정 구조체 기본값이 UE 생성자 기본값을 업그레이드한
// 값이다. golden은 UE C++ 식을 독립으로 옮긴 Python 계산 값이다(float32·double 정밀도를 UE와 같게 —
// Tools/SubsurfaceProfileGolden/make_math_golden.py). libm(expf·powf)이 플랫폼마다 몇 ulp 다를 수
// 있어 상대 1e-6으로 비교한다.
using namespace rocks;
using namespace rocks::material;
namespace subsurface_profile_math_tests_file {

namespace {

// golden 비교 허용 오차다(상대 1e-6 — float 몇 ulp, 0 근처는 절대 1e-9).
constexpr float GoldenRelativeTolerance = 1.0e-6f;
constexpr float GoldenAbsoluteTolerance = 1.0e-9f;

bool Near(float actual, float expected) noexcept {
    return math::IsNearlyEqualRelative(actual, expected, GoldenRelativeTolerance,
                                       GoldenAbsoluteTolerance);
}

bool NearColor(const LinearColor& actual, float r, float g, float b) noexcept {
    return Near(actual.r, r) && Near(actual.g, g) && Near(actual.b, b);
}

bool SameColor(const LinearColor& actual, const LinearColor& expected) noexcept {
    return NearColor(actual, expected.r, expected.g, expected.b);
}

} // namespace

// Burley profile·scaling factor 식이 UE 식과 같다.
TEST(SubsurfaceProfileMath_BurleyFunctionsMatchGolden) {
    CHECK(Near(BurleyDiffusionProfile(1.5f, 0.6f, BurleySearchLightScalingFactor(0.6f), 2.0f),
               0.019904416f));
    CHECK(Near(BurleyDiffusionProfile(0.0f, 0.9f, BurleySearchLightScalingFactor(0.9f), 0.5f),
               2.013373f));
    CHECK(Near(BurleyTransmissionProfile(1.5f, 0.6f, BurleySearchLightScalingFactor(0.6f), 2.0f),
               0.17154363f));
    CHECK(Near(BurleyPerpendicularScalingFactor(0.3f), 2.425f));
    CHECK(Near(BurleyDiffuseSurfaceScalingFactor(0.3f), 2.475f));
    CHECK(Near(BurleySearchLightScalingFactor(0.3f), 3.500081f));

    // DMFP 0 이하는 0이다(UE L <= 0 갈래).
    CHECK(BurleyDiffusionProfile(1.0f, 0.5f, 3.5f, 0.0f) == 0.0f);
    CHECK(BurleyTransmissionProfile(1.0f, 0.5f, 3.5f, -1.0f) == 0.0f);
}

// MFP↔DMFP 변환이 UE 식(비율은 double 나눗셈)과 같고 alpha는 1이다.
TEST(SubsurfaceProfileMath_MeanFreePathConversionsMatchGolden) {
    const LinearColor albedo(0.6f, 0.45f, 0.3f, 1.0f);
    const LinearColor distance(2.0f, 1.0f, 0.5f, 1.0f);
    const LinearColor mfp = BurleyMeanFreePathFromDiffuse(albedo, distance);
    CHECK(NearColor(mfp, 0.38874438f, 0.2897335f, 0.20785232f));
    CHECK(mfp.a == 1.0f);
    const LinearColor dmfp = BurleyDiffuseFromMeanFreePath(albedo, distance);
    CHECK(NearColor(dmfp, 10.289538f, 3.4514475f, 1.202777f));

    // 두 변환은 서로 역이다(float 반올림 안).
    const LinearColor back = BurleyDiffuseFromMeanFreePath(albedo, mfp);
    CHECK(math::IsNearlyEqualRelative(back.r, distance.r, 1.0e-5f, 0.0f));
    CHECK(math::IsNearlyEqualRelative(back.g, distance.g, 1.0e-5f, 0.0f));
    CHECK(math::IsNearlyEqualRelative(back.b, distance.b, 1.0e-5f, 0.0f));
}

// Separable falloff 근사(double 상수 다항식)가 UE와 같다.
TEST(SubsurfaceProfileMath_FalloffMappingMatchesGolden) {
    const SubsurfaceFalloffMapping a = MapSubsurfaceFalloffColor(0.37f);
    CHECK(Near(a.surfaceAlbedo, 0.33526f));
    CHECK(Near(a.diffuseMeanFreePath, 0.19837543f));
    const SubsurfaceFalloffMapping b = MapSubsurfaceFalloffColor(0.5f);
    CHECK(Near(b.surfaceAlbedo, 0.45304f));
    CHECK(Near(b.diffuseMeanFreePath, 0.2702375f));
    const SubsurfaceFalloffMapping c = MapSubsurfaceFalloffColor(1.0f);
    CHECK(Near(c.surfaceAlbedo, 0.90604f));
    CHECK(Near(c.diffuseMeanFreePath, 2.2295f));
}

// 설정 구조체 기본값은 UE 생성자 기본값을 업그레이드한 값이다(UE 기본 에셋이 렌더러에 보이는 값).
TEST(SubsurfaceProfileMath_SettingsDefaultsAreUpgradedUnrealDefaults) {
    const SubsurfaceProfileSettings defaults;
    const SubsurfaceProfileSettings upgraded =
        UpgradeSubsurfaceProfile(SubsurfaceProfileLegacySettings{});
    // 같은 libm 위에서 bit 같다(기본 에셋 = UE 업그레이드 결과). 다른 플랫폼 powf가 1 ulp 다르면
    // 여기서 드러난다.
    CHECK(defaults.surfaceAlbedo == upgraded.surfaceAlbedo);
    CHECK(defaults.meanFreePathColor == upgraded.meanFreePathColor);
    CHECK(defaults.meanFreePathDistance == upgraded.meanFreePathDistance);
    CHECK(defaults.worldUnitScale == upgraded.worldUnitScale);
    CHECK(defaults.tint == upgraded.tint);
    CHECK(defaults.boundaryColorBleed == upgraded.boundaryColorBleed);
    CHECK(defaults.implementation == upgraded.implementation);
    CHECK(defaults.extinctionScale == upgraded.extinctionScale);
    CHECK(defaults.normalScale == upgraded.normalScale);
    CHECK(defaults.distanceScale == upgraded.distanceScale);
    CHECK(defaults.scatteringDistribution == upgraded.scatteringDistribution);
    CHECK(defaults.ior == upgraded.ior);
    CHECK(defaults.roughness0 == upgraded.roughness0);
    CHECK(defaults.roughness1 == upgraded.roughness1);
    CHECK(defaults.lobeMix == upgraded.lobeMix);
    CHECK(defaults.transmissionTintColor == upgraded.transmissionTintColor);

    // 업그레이드 값 자체도 golden과 같다(normalization·0.1 하한 두 갈래를 거친다).
    CHECK(NearColor(upgraded.surfaceAlbedo, 0.90604f, 0.33526f, 0.27184f));
    CHECK(NearColor(upgraded.meanFreePathColor, 0.21203695f, 0.18212554f, 0.17358401f));
    CHECK(Near(upgraded.meanFreePathDistance, 0.1f));
    CHECK(Near(upgraded.worldUnitScale, 0.3333333f));
    CHECK(NearColor(upgraded.tint, 0.48f, 0.41f, 0.28f));
    CHECK(defaults.implementation == SubsurfaceImplementation::Burley);
}

// Separable profile의 DMFP가 1 이하이면 정규화하지 않고 거리를 그대로 나눈다.
TEST(SubsurfaceProfileMath_UpgradeSeparableWithoutNormalization) {
    SubsurfaceProfileLegacySettings legacy;
    legacy.falloffColor = LinearColor(0.5f, 0.3f, 0.2f, 1.0f);
    legacy.subsurfaceColor = LinearColor(0.7f, 0.6f, 0.5f, 1.0f);
    legacy.scatterRadius = 3.0f;
    const SubsurfaceProfileSettings upgraded = UpgradeSubsurfaceProfile(legacy);
    CHECK(NearColor(upgraded.surfaceAlbedo, 0.45304f, 0.27184f, 0.18124f));
    CHECK(NearColor(upgraded.meanFreePathColor, 0.418582f, 0.38691866f, 0.32799035f));
    CHECK(Near(upgraded.meanFreePathDistance, 0.1f));
    CHECK(Near(upgraded.worldUnitScale, 0.3333333f));
    CHECK(NearColor(upgraded.tint, 0.7f, 0.6f, 0.5f));

    // 한 단계씩 부르면 표지가 켜진다.
    SubsurfaceProfileLegacySettings stepwise = legacy;
    UpgradeSeparableToBurley(stepwise);
    CHECK(stepwise.burleyEnabled);
    CHECK(!stepwise.meanFreePathEnabled);
    UpgradeDiffuseMeanFreePathToMeanFreePath(stepwise);
    CHECK(stepwise.meanFreePathEnabled);
    CHECK(SameColor(stepwise.meanFreePathColor, upgraded.meanFreePathColor));
}

// 이미 Burley인 DMFP profile은 MFP 업그레이드만 거치고, MFP 거리가 0.1 이상이면 색을 줄이지 않는다.
TEST(SubsurfaceProfileMath_UpgradeDiffuseMeanFreePathAboveFloor) {
    SubsurfaceProfileLegacySettings legacy;
    legacy.burleyEnabled = true;
    legacy.surfaceAlbedo = LinearColor(0.6f, 0.45f, 0.3f, 1.0f);
    legacy.meanFreePathColor = LinearColor(1.0f, 0.5f, 0.25f, 1.0f);
    legacy.meanFreePathDistance = 5.0f;
    legacy.worldUnitScale = 0.2f;
    legacy.tint = LinearColor(0.9f, 0.8f, 0.7f, 1.0f);
    const SubsurfaceProfileSettings upgraded = UpgradeSubsurfaceProfile(legacy);
    CHECK(NearColor(upgraded.surfaceAlbedo, 0.6f, 0.45f, 0.3f));
    CHECK(NearColor(upgraded.meanFreePathColor, 1.0f, 0.7453059f, 0.5346761f));
    CHECK(Near(upgraded.meanFreePathDistance, 0.97186095f));
    CHECK(Near(upgraded.worldUnitScale, 0.6666666f));
    CHECK(NearColor(upgraded.tint, 0.9f, 0.8f, 0.7f));

    // 두 표지가 켜진 값은 그대로 옮긴다.
    SubsurfaceProfileLegacySettings current = legacy;
    current.meanFreePathEnabled = true;
    const SubsurfaceProfileSettings copied = UpgradeSubsurfaceProfile(current);
    CHECK(SameColor(copied.meanFreePathColor, legacy.meanFreePathColor));
    CHECK(copied.meanFreePathDistance == legacy.meanFreePathDistance);
    CHECK(copied.worldUnitScale == legacy.worldUnitScale);
}

// 행 0 기본 skin은 업그레이드한 기본값에 UE 세 보정을 적용한 값이다.
TEST(SubsurfaceProfileMath_DefaultSkinMatchesGolden) {
    const SubsurfaceProfileSettings skin = DefaultSkinSubsurfaceProfile();
    CHECK(NearColor(skin.surfaceAlbedo, 0.90604f, 0.33526f, 0.27184f));
    CHECK(NearColor(skin.meanFreePathColor, 0.21203695f, 0.18212554f, 0.17358401f));
    CHECK(Near(skin.meanFreePathDistance, 0.1f));
    CHECK(Near(skin.worldUnitScale, 0.3333333f));
    CHECK(NearColor(skin.tint, 0.48f, 0.41f, 0.28f));
    CHECK(Near(skin.extinctionScale, 3.1f));
    CHECK(Near(skin.distanceScale, 10.0f));
    CHECK(NearColor(skin.transmissionTintColor, 0.90604f, 0.33526f, 0.27184f));
    CHECK(skin.scatteringDistribution == 0.93f);
    CHECK(skin.ior == 1.55f);
    CHECK(skin.implementation == SubsurfaceImplementation::Burley);
}

} // namespace subsurface_profile_math_tests_file
