#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>
#include <TerrainTools/Sculpt/TerrainMirrorOperation.h>

namespace rocks {

// Mirror 도구의 설정 값이다(Docs/Design/Terrain 8.9.7절 — 기본값과 범위는 UE
// ULandscapeEditorObject). 선의 자리는 들지 않는다. 지형마다 달라 저장하지 않는 값이다.
//
// 사용 예:
//   TerrainMirrorValues values;
//   values.operation = TerrainMirrorOperation::MinusYToPlusY;
//   auto changed = MirrorTerrain(world, terrainGuid, layerGuid, values, point, sink);
ROCKS_STRUCT()
struct ROCKS_TERRAINTOOLS_API TerrainMirrorValues {
    ROCKS_GENERATED_BODY()

    // UE가 적용할 때 자르는 값이다.
    static constexpr int32 MaxSmoothingWidth = 32768;

    ROCKS_PROPERTY(Edit, Category = "Tool Settings", DisplayName = "Operation",
                   Help = "Type of mirroring operation to perform. For example, \"-X to +X\" "
                          "copies and flips the -X half of the terrain onto the +X half.")
    TerrainMirrorOperation operation = TerrainMirrorOperation::MinusXToPlusX;

    // 선의 양쪽에서 두 값을 섞는 정점 수다.
    ROCKS_PROPERTY(Edit, Category = "Tool Settings", DisplayName = "Smoothing Width", Min = 0,
                   Max = 32768, SliderMin = 0, SliderMax = 20,
                   Help = "Number of vertices either side of the mirror plane to smooth over.")
    int32 smoothingWidth = 0;

    // smoothingWidth가 0–MaxSmoothingWidth이고 operation이 아는 값인지다.
    bool IsValid() const noexcept;

    // 범위 밖의 값을 가장 가까운 끝으로 바꾼 사본이다. 모르는 operation은 기본값이 된다.
    TerrainMirrorValues Clamped() const noexcept;

    friend bool operator==(const TerrainMirrorValues&,
                           const TerrainMirrorValues&) noexcept = default;
};

} // namespace rocks
