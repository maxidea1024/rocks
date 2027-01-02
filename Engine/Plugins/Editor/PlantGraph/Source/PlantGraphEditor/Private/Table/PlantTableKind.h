#pragma once

#include <Base/Types.h>

namespace rocks::plant {

// 자료 표의 종류다(Docs/Design/Foliage 21.8절).
enum class PlantTableKind : uint8 {
    Points,
    Branches,
    Leaves,
    Bones,
    Seeds
};

inline constexpr uint32 PlantTableKindCount = 5;

} // namespace rocks::plant
