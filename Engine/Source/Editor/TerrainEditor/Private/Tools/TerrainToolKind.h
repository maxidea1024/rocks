#pragma once

#include <Base/Types.h>

namespace rocks {

// 지형 편집 모드의 도구다(Docs/Design/Terrain 7.9.4절과 8.9.3절 — UE FLandscapeTool). 도구가 드는
// 모드와 도구 막대의 순서는 TerrainToolTable.h가 정한다.
enum class TerrainToolKind : uint8 {
    // --- Manage
    New,
    ImportExport,
    Select,
    Add,
    Delete,
    Resize,
    // --- Sculpt
    Sculpt,
    Erase,
    Smooth,
    Flatten,
    Ramp,
    Erosion,
    HydroErosion,
    Noise,
    Visibility,
    Mirror,
    CopyPaste,
    // 화면 이름은 Region Selection이다.
    Mask
};

// 도구의 수다.
inline constexpr usize TerrainToolKindCount = 18;

} // namespace rocks
