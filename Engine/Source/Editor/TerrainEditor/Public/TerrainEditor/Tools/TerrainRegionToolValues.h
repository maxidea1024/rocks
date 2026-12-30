#pragma once

#include <Meta/Annotations.h>
#include <TerrainEditor/Tools/TerrainRegionSnap.h>
#include <TerrainTools/Region/TerrainPasteMode.h>

namespace rocks {

// Copy/Paste 도구의 설정 값이다(Docs/Design/Terrain 8.9.7절 — 기본값은 UE ULandscapeEditorObject).
// 상자의 자리는 들지 않는다. 지형마다 달라 저장하지 않는 값이다.
//
// 사용 예:
//   TerrainRegionToolValues values;
//   values.pasteMode = TerrainPasteMode::Raise;
//   values.snap = TerrainRegionSnap::Vertex;
ROCKS_STRUCT()
struct ROCKS_TERRAINEDITOR_API TerrainRegionToolValues {
    ROCKS_GENERATED_BODY()

    ROCKS_PROPERTY(Edit, Category = "Tool Settings", DisplayName = "Paste Mode",
                   Help = "Whether to paste will only raise, only lower, or both.")
    TerrainPasteMode pasteMode = TerrainPasteMode::Both;

    // 높이와 함께 칠 layer와 구멍을 모두 복사한다.
    ROCKS_PROPERTY(Edit, Category = "Tool Settings", DisplayName = "Gizmo copy/paste all layers",
                   Help = "If set, copies and pastes the heights and every paint layer, otherwise "
                          "only the heights.")
    bool copiesAllLayers = true;

    ROCKS_PROPERTY(Edit, Category = "Tool Settings", DisplayName = "Snap Gizmo to Terrain grid",
                   Help = "Allows to snap the copied data to a grid.")
    TerrainRegionSnap snap = TerrainRegionSnap::None;

    // Region 붓의 가장자리를 붓의 감쇠만큼 줄인다.
    ROCKS_PROPERTY(Edit, Category = "Tool Settings", DisplayName = "Use Smooth Gizmo Brush",
                   Help = "Smooths the edges of the gizmo data into the terrain. Without this, the "
                          "edges of the pasted data will be sharp.")
    bool smoothsEdge = true;

    // pasteMode와 snap이 아는 값인지다.
    bool IsValid() const noexcept;

    // 모르는 값을 기본값으로 바꾼 사본이다.
    TerrainRegionToolValues Clamped() const noexcept;

    friend bool operator==(const TerrainRegionToolValues&,
                           const TerrainRegionToolValues&) noexcept = default;
};

} // namespace rocks
