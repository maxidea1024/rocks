#pragma once

#include <Base/Types.h>

namespace rocks {

// layer 항목 기록(TerrainLayerEntryRecord)의 종류다(Docs/Design/Terrain 5.5절 TN2d2).
//
// - Added: component 편집 원천에 edit layer 항목을 넣는다(되돌림은 그 항목이 있으면 뺀다).
// - Removed: 항목을 뺀다(되돌림은 그 항목이 없으면 기록한 자리에 넣는다).
enum class TerrainLayerEntryChange : uint8 {
    Added,
    Removed
};

} // namespace rocks
