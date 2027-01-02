#pragma once

#include <Base/Types.h>

namespace rocks {

// 채널 원소 하나의 이번 step 생성 수와 배율이다(UE FNDIDataChannelRead_EmitterSpawnInfo — Docs/
// Design/Plume/12-GameplayIntegration/12.15-Pu11c1ChannelPorts.ko.md 12.15.7절). 처음 값은 수
// 0·배율 1이다(PUD590).
struct ChannelSpawnCount {
    uint32 count = 0;
    float scale = 1.0f;
};

} // namespace rocks
