#pragma once

#include <Base/Types.h>

namespace rocks {

// 합친 생성 실행의 exec 번호 구간 하나다(UE 2의 거듭제곱 칸 표의 한 칸 — 12.15.7절).
// - execStart·length: 이 구간의 첫 exec 번호와 길이다(구간은 exec 차례로 잇닿는다).
// - spawnStart: 구간 첫 입자의 그 원소 안 번호(NDC Spawn Index)다.
// - element: 원소 번호다.
struct ChannelSpawnRange {
    uint32 execStart = 0;
    uint32 length = 0;
    uint32 spawnStart = 0;
    int32 element = 0;
};

} // namespace rocks
