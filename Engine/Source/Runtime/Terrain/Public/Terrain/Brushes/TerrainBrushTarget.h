#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks {

// 스크립트 brush가 한 번에 그리는 값의 종류다(Docs/Design/Terrain 18.4절 — UE
// ELandscapeToolTargetType).
ROCKS_ENUM(ScriptType)
enum class TerrainBrushTarget : uint8 {
    // 지형의 높이다(cm).
    Height,
    // 칠 layer 하나의 weight다(0–1).
    Weight,
    // 구멍이다(0–1, 1이면 구멍).
    Visibility
};

} // namespace rocks
