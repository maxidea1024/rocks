#pragma once

#include <Core/Memory/Allocator.h>
#include <Core/Text/String.h>
#include <Meta/Annotations.h>
#include <Terrain/Brushes/TerrainBrushArea.h>
#include <Terrain/Brushes/TerrainBrushTarget.h>

namespace rocks {

// 스크립트 brush가 이번 부름에서 그릴 것이다(Docs/Design/Terrain 18.4절 — UE
// FLandscapeBrushParameters). TerrainBrush::RenderLayer가 받는다.
//
// 사용 예(Sparks — 칠 layer마다 다른 세기):
//   override fn ReceiveRenderLayer(layer: TerrainBrushLayer) {
//       let strength = layer.LayerName == "Rock" ? 1.0 : 0.25;
//       ...
//   }
ROCKS_STRUCT(ScriptType)
struct ROCKS_TERRAIN_API TerrainBrushLayer {
    ROCKS_GENERATED_BODY()

    explicit TerrainBrushLayer(Allocator& allocator) noexcept : layerName(allocator) {
    }

    ROCKS_PROPERTY(Transient, ScriptReadOnly) TerrainBrushArea area;
    ROCKS_PROPERTY(Transient, ScriptReadOnly)
    TerrainBrushTarget target = TerrainBrushTarget::Height;
    // Weight일 때 칠 layer의 이름이다. 다른 종류면 비었다.
    ROCKS_PROPERTY(Transient, ScriptReadOnly) String layerName;
};

} // namespace rocks
