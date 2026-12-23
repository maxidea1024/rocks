#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/Types.h>
#include <TerrainTools/Display/TerrainBrushShape.h>
#include <TerrainTools/Sculpt/TerrainFlattenMode.h>
#include <TerrainTools/Sculpt/TerrainNoiseMode.h>

namespace rocks {

// Sculpt 도구들의 설정 값이다(Docs/Design/Terrain 7.5절과 8.9.2절 — 기본값은 UE
// ULandscapeEditorObject). 에디터는 TerrainToolSettings에서 채우고, 시험과 명령줄은 바로 쓴다.
struct ROCKS_TERRAINTOOLS_API TerrainSculptValues {
    // 도구 세기와 펜 압력을 곱한 값이다.
    float strength = 0.3f;

    // 바깥 반경(cm)과 줄어드는 부분의 비율(0–1)이다.
    float brushRadius = 2048.0f;
    float brushFalloff = 0.5f;
    TerrainBrushShape brushShape = TerrainBrushShape::Smooth;

    // 선택 영역의 mask를 붓에 곱한다. invertsRegion이면 고른 곳을 뺀 나머지에 듣는다.
    bool usesRegion = true;
    bool invertsRegion = true;

    // Smooth와 Flatten이 아래 layer까지 합친 높이로 계산한다.
    bool combinesLayers = true;

    // Sculpt가 평균 평면을 채운다.
    bool usesClay = false;

    // Smooth가 평균하는 둘레의 정점 수다. smoothsDetail이면 대신 detailScale(0–0.99)로 고주파를
    // 없앤다.
    int32 smoothRadius = 4;
    bool smoothsDetail = false;
    float detailScale = 0.3f;

    TerrainFlattenMode flattenMode = TerrainFlattenMode::Both;
    // 처음 누른 자리의 기울기를 따른다. usesFlattenHeight면 듣지 않는다.
    bool followsSlope = false;
    // 적용할 때마다 기준 높이를 다시 읽는다.
    bool picksEachTime = false;
    // 누른 자리 대신 flattenHeight(World Z, cm)에 맞춘다.
    bool usesFlattenHeight = false;
    float flattenHeight = 0.0f;
    // 계단 사이의 World 높이(cm)와 모서리를 둥글리는 정도다.
    float terraceInterval = 1.0f;
    float terraceSmoothness = 0.0001f;

    TerrainNoiseMode noiseMode = TerrainNoiseMode::Both;
    // 무늬 하나의 정점 수다.
    float noiseScale = 128.0f;

    // 모든 실수가 유한하고 반경이 0보다 크며 감쇠가 0–1인지다.
    bool IsValid() const noexcept;
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
