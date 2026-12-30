#pragma once

#include <Base/NumericLimits.h>
#include <Base/Types.h>

// Plume IR 값 번호다(Docs/Design/Plume/06-ScriptGraphAndCompile.ko.md 6.12.1절). 값을 정의한 명령의
// 번호와 같다. 조립기가 오류를 기억한 뒤 돌려주는 값은 무효(IsValid 거짓)다. 값은 그 값을 만든
// 조립기·스크립트 안에서만 뜻이 있다.
//
// 사용 예:
//   const PlumeIrValue x = ir.ConstantFloat(1.0f);
//   const PlumeIrInstruction& defining = script.Instructions()[x.index];
namespace rocks {

inline constexpr uint32 PlumeIrInvalidIndex = NumericLimits<uint32>::Max();

struct PlumeIrValue {
    uint32 index = PlumeIrInvalidIndex;

    constexpr bool IsValid() const noexcept {
        return index != PlumeIrInvalidIndex;
    }

    friend constexpr bool operator==(PlumeIrValue left, PlumeIrValue right) noexcept {
        return left.index == right.index;
    }
};

} // namespace rocks
