#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <MaterialCompiler/MaterialIrValue.h>

// 굽기 전체에서 조건이 정해지는 Select·Branch다(Docs/Design/Ignis 14.9.12절 "고정된 전환"). HLOD
// 용도의 훑기와 평가기가 함께 쓴다: 고르지 않은 쪽은 닿지 않은 것으로 본다. 그래서 라이트맵 전용
// 입력에 평가할 수 없는 노드가 있어도 HLOD를 구울 수 있다.
//
// 사용 예:
//   Array<BakeFixedChoice> choices(allocator);
//   if (auto found = FindBakeFixedChoices(values, table, choices); !found) { return found; }
//   PropagateBakeMaterialReach(values, marks, true, leaves, choices);
namespace rocks::bake_material {

class BakeContextTable;

enum class BakeFixedChoice : uint8 {
    // 정해지지 않았거나 Select·Branch가 아니다.
    None = 0,
    // 참 쪽(피연산자 1)을 고른다.
    WhenTrue = 1,
    // 거짓 쪽(피연산자 2)을 고른다.
    WhenFalse = 2
};

// value의 피연산자 at을 읽지 않는지다. choices가 비었으면 늘 거짓이다.
inline bool SkipsBakeOperand(Span<const BakeFixedChoice> choices, usize value, uint32 at) noexcept {
    constexpr uint32 TrueOperand = 1;
    constexpr uint32 FalseOperand = 2;
    if (value >= choices.Size()) {
        return false;
    }

    return (choices[value] == BakeFixedChoice::WhenTrue && at == FalseOperand) ||
           (choices[value] == BakeFixedChoice::WhenFalse && at == TrueOperand);
}

// 값마다의 선택을 out에 둔다. HLOD가 아닌 용도는 out을 비운다: 그 용도들의 진단과 키는 두 쪽을 모두
// 본다. 오류: 할당 실패.
Result<void> FindBakeFixedChoices(Span<const material::IrValue> values,
                                  const BakeContextTable& table,
                                  Array<BakeFixedChoice>& out) noexcept;

} // namespace rocks::bake_material
