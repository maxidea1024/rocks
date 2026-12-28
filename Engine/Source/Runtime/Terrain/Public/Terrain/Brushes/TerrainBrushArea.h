#pragma once

#include <Base/Types.h>
#include <Core/Math/Transform.h>
#include <Meta/Annotations.h>

namespace rocks {

// 스크립트 brush가 그리는 지형의 영역이다(Docs/Design/Terrain 18.4절 — UE
// FLandscapeBrushParameters의 변환과 크기). render target의 texel (x, y)의 가운데가 지형의 정점 (x,
// y)다.
//
// 사용 예(Sparks — 한 정점의 uv 간격을 머티리얼에 준다):
//   Material?.SetScalar("TexelSize", 1.0 / float(layer.Area.SizeX));
ROCKS_STRUCT(ScriptType)
struct ROCKS_TERRAIN_API TerrainBrushArea {
    ROCKS_GENERATED_BODY()

    // (정점 x, 정점 y, 로컬 높이 cm / |지형의 Z scale|)를 world로 옮긴다.
    ROCKS_PROPERTY(Transient, ScriptReadOnly) Transform toWorld;
    // 영역의 정점 수다. render target의 크기와 같다.
    ROCKS_PROPERTY(Transient, ScriptReadOnly) int32 sizeX = 0;
    ROCKS_PROPERTY(Transient, ScriptReadOnly) int32 sizeY = 0;
};

} // namespace rocks
