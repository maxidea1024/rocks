#pragma once

#include <Base/Types.h>

namespace rocks {

// 지형 편집 모드의 도구다(Docs/Design/Terrain 7.9.4절 — UE Manage 모드의 NewLandscape·Select·
// AddComponent·DeleteComponent). 값의 순서는 도구 막대와 `,`·`.` 키가 옮겨 가는 순서다.
enum class TerrainToolKind : uint8 {
    New,
    Select,
    Add,
    Delete
};

inline constexpr usize TerrainToolKindCount = 4;

} // namespace rocks
