#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks {

// 수치를 바꾸는 셈이다(UE EGameplayModOp — Docs/Design/Abilities 2.4절). 살아 있는 변경은 단계마다
//   ((바탕값 + Add의 합) × Multiply ÷ Divide × MultiplyCompound의 곱) + AddFinal의 합
// 으로 모은다.
ROCKS_ENUM(ScriptType)
enum class AttributeOp : uint8 {
    // 곱하기 전에 더한다.
    Add,
    // 곱한다. 여럿이면 늘어난 몫끼리 더한다. 1.1과 1.2는 1.32배가 아니라 1.3배다.
    Multiply,
    // 나눈다. 여럿이면 Multiply처럼 늘어난 몫끼리 더한다.
    Divide,
    // 곱한다. 여럿이면 차례로 곱한다. 1.1과 1.2는 1.32배다.
    MultiplyCompound,
    // 곱한 뒤에 더한다.
    AddFinal,
    // 이 값으로 바꾼다. 여럿이면 먼저 붙은 것이 듣는다.
    Override,
};

} // namespace rocks
