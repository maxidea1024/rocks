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

// 하한보다 작거나 유한하지 않은 값을 하한으로 올린다.
float TerrainLodAtLeast(float value, float minimum) noexcept {
    return math::IsFinite(value) && value > minimum ? value : minimum;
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

    screenSize = TerrainLodAtLeast(TerrainLodOverridden(screenSize, console.overrideLod0ScreenSize),
                                   TerrainLodMinScreenSize);
    lod0Distribution =
        TerrainLodAtLeast(TerrainLodOverridden(lod0Distribution, console.overrideLod0Distribution),
                          TerrainLodMinDistribution);
    lodDistribution =
        TerrainLodAtLeast(TerrainLodOverridden(lodDistribution, console.overrideLodDistribution),
                          TerrainLodMinDistribution);

    TerrainLodSettings settings;
    settings.lodBlendRange =
        TerrainLodAtLeast(TerrainLodOverridden(input.lodBlendRange, console.overrideLodBlendRange),
                          TerrainLodMinBlendRange);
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
