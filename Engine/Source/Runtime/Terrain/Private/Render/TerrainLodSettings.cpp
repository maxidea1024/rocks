// 지형 LOD 설정 계산(Docs/Design/Terrain 3.10.1절 — UE FLandscapeComponentSceneProxy 생성자,
// L/Private/LandscapeRender.cpp:1490–1595).
#include <Terrain/Render/TerrainLodSettings.h>

#include <Core/Math/MathUtility.h>

namespace rocks {

namespace {

// UE ClampMin과 계산 안 하한이다(LandscapeProxy.h:546·576, LandscapeRender.cpp:1398·1547·1557).
constexpr float TerrainLodMinScreenSize = 0.1f;
constexpr float TerrainLodMinDistribution = 1.01f;
constexpr float TerrainLodMinBlendRange = 0.01f;
constexpr float TerrainLodMaxBlendRange = 1.0f;
// 콘솔 변수로 덮어쓴 화면 크기의 하한이다(UE는 넣은 값을 그대로 쓴다 — 제곱이 0이 되지 않을 만큼만
// 막는다).
constexpr float TerrainLodMinOverrideScreenSize = 0.001f;
// 화면 크기와 분포의 상한이다. 필드 상한 10과 배율 상한 100을 곱한 값이라 보통 값은 닿지 않는다.
// 품질별 값에는 필드 상한이 없어 제곱이 무한대가 되지 않게 막는다.
constexpr float TerrainLodMaxValue = 1000.0f;

// [minimum, maximum]으로 맞춘다. 유한하지 않은 값은 하한이다.
float TerrainLodClamped(float value, float minimum, float maximum) noexcept {
    return math::IsFinite(value) && value > minimum ? math::Min(value, maximum) : minimum;
}

// 0보다 큰 덮어쓰기 값만 쓴다(UE 콘솔 변수 규칙).
float TerrainLodOverridden(float value, float overrideValue) noexcept {
    return overrideValue > 0.0f ? overrideValue : value;
}

} // namespace

int32 TerrainLodSettings::MaxLodIndex(int32 subsectionSizeQuads) noexcept {
    int32 index = -1;
    for (int32 verts = 1; verts < subsectionSizeQuads + 1; verts *= 2) {
        ++index;
    }

    return index < 0 ? 0 : index;
}

TerrainLodSettings TerrainLodSettings::Compute(const TerrainLodInput& input,
                                               const TerrainLodConsoleValues& console) noexcept {
    float screenSize = input.lod0ScreenSize;
    float lod0Distribution = input.lod0Distribution;
    float lodDistribution = input.lodDistribution;
    if (!input.scalable) {
        lod0Distribution *= console.lod0DistributionScale;
        lodDistribution *= console.lodDistributionScale;
    }

    // 필드 하한은 덮어쓰기 전에 적용한다(콘솔 변수는 그보다 작은 값도 넣을 수 있다).
    screenSize = TerrainLodClamped(screenSize, TerrainLodMinScreenSize, TerrainLodMaxValue);
    screenSize = TerrainLodClamped(TerrainLodOverridden(screenSize, console.overrideLod0ScreenSize),
                                   TerrainLodMinOverrideScreenSize, TerrainLodMaxValue);
    lod0Distribution =
        TerrainLodClamped(TerrainLodOverridden(lod0Distribution, console.overrideLod0Distribution),
                          TerrainLodMinDistribution, TerrainLodMaxValue);
    lodDistribution =
        TerrainLodClamped(TerrainLodOverridden(lodDistribution, console.overrideLodDistribution),
                          TerrainLodMinDistribution, TerrainLodMaxValue);

    TerrainLodSettings settings;
    settings.lodBlendRange =
        TerrainLodClamped(TerrainLodOverridden(input.lodBlendRange, console.overrideLodBlendRange),
                          TerrainLodMinBlendRange, TerrainLodMaxBlendRange);
    settings.lod0ScreenSizeSquared = screenSize * screenSize;
    const float lod1ScreenSize = screenSize / lod0Distribution;
    settings.lod1ScreenSizeSquared = lod1ScreenSize * lod1ScreenSize;
    settings.lodOnePlusDistributionScalarSquared = lodDistribution * lodDistribution;

    int32 lastLod = MaxLodIndex(input.subsectionSizeQuads);
    if (input.maxLodLevel >= 0) {
        lastLod = math::Min(lastLod, input.maxLodLevel);
    }

    if (input.forcedLod >= 0) {
        lastLod = math::Min(lastLod, input.forcedLod);
        settings.forcedLod = lastLod;
    }

    settings.lastLodIndex = lastLod;
    // 마지막 LOD 자리의 화면 크기다. 사슬은 늘 subsection 크기에서 나온 최대 LOD까지의 식이라
    // 자르기와 관계없이 같은 값이다.
    float lastScreenSize = screenSize;
    for (int32 lod = 1; lod <= lastLod; ++lod) {
        lastScreenSize /= lod == 1 ? lod0Distribution : lodDistribution;
    }

    settings.lastLodScreenSizeSquared = lastScreenSize * lastScreenSize;
    return settings;
}

} // namespace rocks
