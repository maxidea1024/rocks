#pragma once

#include <Base/Types.h>

// 강성 식 없이 값 그대로인 weight map 표다(Docs/Design/ClothSimulation 9.6.3절 — UE
// FPBDWeightMap::ApplyValues 항등). tether 배율이 쓴다. map이 있으면 16칸, 없으면 1칸이다. 값이
// 바뀌었을 때만 표를 다시 계산한다.
namespace rocks {

struct ClothWeightTable {
    // UE FPBDWeightMap 기본 TableSize다.
    static constexpr uint32 TableCapacity = 16;

    // 표 칸 수다(1 또는 TableCapacity — 구속을 만들 때 정한다).
    uint32 tableSize = 1;
    float table[TableCapacity] = {};
    // 표를 만든 low·high다. prepared가 거짓이면 아직 만들지 않았다.
    float low = 0.0f;
    float high = 0.0f;
    bool prepared = false;
};

} // namespace rocks
