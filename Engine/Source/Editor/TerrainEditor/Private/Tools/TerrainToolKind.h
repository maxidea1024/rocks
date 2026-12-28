#pragma once

#include <Base/Types.h>

namespace rocks {

// 지형 편집 모드의 도구다(Docs/Design/Terrain 7.9.4절, 8.9.3절, 8.10.3절 — UE FLandscapeTool).
// 탭마다 이어진 묶음이고, 화면 이름이 같은 도구도 탭이 다르면 다른 값이다. 도구 막대의 순서는
// TerrainToolTable.h가 정한다.
enum class TerrainToolKind : uint8 {
    // --- Manage
    New,
    ImportExport,
    Select,
    Add,
    Delete,
    Resize,
    Splines,
    ScriptBrush,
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
    Mask,
    // --- Paint
    Paint,
    PaintSmooth,
    PaintFlatten,
    PaintNoise,
    // Mask와 같은 일을 하지만 Paint 탭의 붓을 쓴다.
    PaintMask
};

// 도구의 수다.
inline constexpr usize TerrainToolKindCount = 25;

} // namespace rocks
