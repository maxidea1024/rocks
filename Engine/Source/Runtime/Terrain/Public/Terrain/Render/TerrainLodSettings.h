#pragma once

#include <Base/Types.h>
#include <Terrain/Render/TerrainLodConsoleValues.h>
#include <Terrain/Render/TerrainLodInput.h>

namespace rocks {

// 지형 component의 LOD 렌더 값이다(Docs/Design/Terrain 3.1절 1·3.10.1절 — UE
// FLandscapeComponentSceneProxy 생성자, L/Private/LandscapeRender.cpp:1490–1595). 화면 크기는
// 제곱으로 둔다. render::TerrainRenderDesc의 같은 이름 칸에 그대로 들어가고 렌더러 검사(LOD 0² >
// LOD 1², 분포² > 1, 섞기 범위 > 0)를 늘 지난다.
//
// 사용 예:
//   const TerrainLodSettings lod =
//       TerrainLodSettings::Compute(input, TerrainLodConsoleValues::Current());
struct TerrainLodSettings {
    float lod0ScreenSizeSquared = 0.0f;
    float lod1ScreenSizeSquared = 0.0f;
    float lodOnePlusDistributionScalarSquared = 0.0f;
    float lastLodScreenSizeSquared = 0.0f;
    int32 lastLodIndex = 0;
    // 강제 LOD다(없으면 −1, 있으면 lastLodIndex와 같다).
    int32 forcedLod = -1;
    float lodBlendRange = 0.0f;

    // subsection 크기에서 나온 마지막 LOD 번호다(UE CeilLogTwo(SubsectionSizeQuads + 1) − 1). 예:
    // MaxLodIndex(63) == 5.
    ROCKS_TERRAIN_API static int32 MaxLodIndex(int32 subsectionSizeQuads) noexcept;

    // 입력 하나를 계산한다. 범위 밖 값은 경계로 맞추고 유한하지 않은 값은 하한이다: 화면 크기
    // 0.1–1000(콘솔 변수로 덮어쓴 값은 0.001부터), 분포 1.01–1000, 섞기 범위 0.01–1.
    ROCKS_TERRAIN_API static TerrainLodSettings
    Compute(const TerrainLodInput& input, const TerrainLodConsoleValues& console) noexcept;

    friend bool operator==(const TerrainLodSettings&, const TerrainLodSettings&) noexcept = default;
};

} // namespace rocks
