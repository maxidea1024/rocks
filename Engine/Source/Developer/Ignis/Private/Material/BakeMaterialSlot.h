#pragma once

#include <Base/Types.h>

// 값 하나의 묶음 칸이다(Docs/Design/Ignis 14.9.2절 "묶음"·"형").
//
// 칸 하나는 width개 32 bit word다. 성분 순서대로(행렬은 행 우선 — 행 r 열 c가 r × 열 수 + c)
// Float는 binary32 bit, Int·UInt는 그 bit, Bool은 0·1, Double은 (tile, offset) float bit 두 word다
// (MaterialDouble.rsh와 같은 tile + offset 쌍). wide면 칸이 묶음 칸 수만큼 칸 번호 순으로 이어지고,
// 아니면 묶음 공통 한 칸이다(빈도 Constant·Static·Uniform·Instance이고 perLane 문맥 값이 닿지
// 않은 값 — 읽을 때 넓힌다).
//
// 사용 예:
//   const uint32* x = operand.Lane(lane);    // 좁은 칸이면 lane과 관계없이 그 한 칸
//   out.Lane(lane)[0] = x[0];
namespace rocks::bake_material {

struct BakeMaterialSlot {
    uint32* words = nullptr;
    uint32 width = 0;
    bool wide = false;

    // lane 칸의 첫 word다.
    uint32* Lane(uint32 lane) const noexcept {
        return wide ? words + lane * width : words;
    }
};

} // namespace rocks::bake_material
