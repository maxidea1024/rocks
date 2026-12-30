#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks {

// 붓이 칠하지 못하는 component를 정한다(Docs/Design/Terrain 8.10.2절 — UE
// ELandscapeLayerPaintingRestriction).
ROCKS_ENUM()
enum class TerrainPaintingRestriction : uint8 {
    None ROCKS_ENUMERATOR(DisplayName = "None", Help = "No restriction, can paint anywhere.") = 0,
    // TerrainProxy::maxPaintedLayersPerComponent를 넘게 하지 않는다.
    LayerCount ROCKS_ENUMERATOR(
        DisplayName = "Limit Layer Count",
        Help = "Only adds a layer to a component that has fewer painted layers than the terrain's "
               "Max Painted Layers Per Component.") = 1,
    // 이미 그 layer가 칠해진 component만 칠한다.
    ExistingOnly
    ROCKS_ENUMERATOR(DisplayName = "Existing Layers Only",
                     Help = "Only paints on components that already have this layer.") = 2,
    // component의 허용 목록에 있는 layer만 칠한다.
    AllowList ROCKS_ENUMERATOR(
        DisplayName = "Component Allow List",
        Help = "Only paints on components that allow this layer. Hold = or - while painting to "
               "allow or disallow it.") = 3
};

} // namespace rocks
