#pragma once

#include <Base/Types.h>

// 구속 하나 묶음의 PBD 강성 표다(Docs/Design/ClothSimulation 9.4.2절 — UE FPBDStiffness·
// FPBDWeightMap). weight map이 있으면 16칸, 없으면 1칸이다. substep마다 dt·반복 수·강성 값이
// 바뀌었을 때만 표를 다시 계산한다.
namespace rocks {

struct ClothStiffness {
    // UE FPBDStiffness::DefaultTableSize다.
    static constexpr uint32 TableCapacity = 16;

    // 표 칸 수다(1 또는 TableCapacity — 구속 목록을 만들 때 정한다).
    uint32 tableSize = 1;
    float table[TableCapacity] = {};
    // 표를 만든 강성 값([0, 1]로 자름)·dt·반복 수다. prepared가 거짓이면 아직 만들지 않았다.
    float low = 0.0f;
    float high = 0.0f;
    float preparedDt = 0.0f;
    uint32 preparedIterations = 0;
    bool prepared = false;
};

} // namespace rocks
