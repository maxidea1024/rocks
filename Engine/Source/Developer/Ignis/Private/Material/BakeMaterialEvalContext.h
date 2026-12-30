#pragma once

#include "BakeMaterialBatch.h"
#include "BakeMaterialInputs.h"
#include "BakeMaterialSlot.h"
#include "BakeMaterialStageState.h"

#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <MaterialCompiler/MaterialIrValue.h>

// 연산 평가 함수가 받는 문맥이다(Docs/Design/Ignis 14.9.2절 "연산 테이블"). 평가기가 묶음마다
// 만든다. 피연산자 칸은 평가 함수를 부르기 전에 모두 계산되어 있다(Branch는 고른 쪽만 — 평가기).
namespace rocks::bake_material {

struct BakeMaterialEvalContext {
    // 모듈 값 전체다(값 번호로 찾는다).
    Span<const material::IrValue> values;
    // 값 번호마다의 칸이다(닿지 않은 값은 words가 null).
    Span<const BakeMaterialSlot> slots;
    const BakeMaterialBatch* batch = nullptr;
    BakeMaterialInputs* inputs = nullptr;
    // 평가 단계 상태다(정점·픽셀 단계, 꼭짓점 칸, 평가기가 채우는 문맥 값 — IG4a2b).
    const BakeMaterialStageState* stage = nullptr;

    // out에 쓰는 칸 수다(wide면 묶음 칸 수, 아니면 1).
    uint32 Lanes(const BakeMaterialSlot& out) const noexcept {
        return out.wide ? batch->laneCount : 1;
    }

    // value의 at번째 피연산자 칸이다.
    const BakeMaterialSlot& Operand(const material::IrValue& value, uint32 at) const noexcept {
        return slots[value.operands[at]];
    }

    // value의 at번째 피연산자 값이다.
    const material::IrValue& OperandValue(const material::IrValue& value,
                                          uint32 at) const noexcept {
        return values[value.operands[at]];
    }
};

// 연산 평가 함수다. value를 계산해 out(그 값의 칸)을 채운다.
// 오류: 계약 위반(InvalidArgument — 모듈에 남으면 안 되는 연산·형), 형 계약 위반(TypeMismatch —
// Extern·Library), 아직 평가 함수가 없는 연산(Unsupported), 공급 오류(그대로).
using BakeMaterialEvalFunction = Result<void> (*)(const BakeMaterialEvalContext& context,
                                                  const material::IrValue& value,
                                                  BakeMaterialSlot out) noexcept;

} // namespace rocks::bake_material
