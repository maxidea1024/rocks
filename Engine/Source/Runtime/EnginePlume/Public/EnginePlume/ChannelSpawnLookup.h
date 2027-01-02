#pragma once

#include <Base/Types.h>

namespace rocks {

// GetNDCSpawnData 답 하나다(찾지 못하면 셋 다 −1).
struct ChannelSpawnLookup {
    int32 element = -1;
    int32 spawnIndex = -1;
    int32 spawnCount = -1;
};

} // namespace rocks
