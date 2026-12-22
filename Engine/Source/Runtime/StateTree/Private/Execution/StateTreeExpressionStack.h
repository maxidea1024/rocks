#pragma once

#include <Base/Types.h>
#include <Platform/Fatal.h>
#include <StateTree/StateTreeTypes.h>

namespace rocks {

// 들여쓰기로 묶은 식의 값 stack이다(UE TestAllConditions·EvaluateUtility의 Operands·Values —
// Docs/Design/StateTree 4.12·10.3절). 항을 목록 순서로 넣으면 닫힌 괄호까지 합친다. 단락 평가는
// 없다.
//
// 사용 예:
//   StateTreeExpressionStack<bool> expression;
//   expression.Push(node.Operand(), node.DeltaIndent(), value,
//                   [](StateTreeExpressionOperand operand, bool left, bool right) noexcept {
//                       return operand == StateTreeExpressionOperand::Or ? left || right
//                                                                        : left && right;
//                   });
//   return expression.Result();
template <class Value>
class StateTreeExpressionStack {
public:
    // 항 하나를 넣는다. 첫 항의 operand는 보지 않는다. combine(operand, left, right)은 Copy가 아닌
    // 연산의 결과다.
    template <class Combine>
    void Push(StateTreeExpressionOperand operand, int32 deltaIndent, Value value,
              Combine&& combine) noexcept {
        const uint32 open = static_cast<uint32>(deltaIndent > 0 ? deltaIndent : 0) + 1;
        const uint32 close = static_cast<uint32>(deltaIndent < 0 ? -deltaIndent : 0) + 1;
        operands_[level_] = first_ ? StateTreeExpressionOperand::Copy : operand;
        first_ = false;
        level_ += open;
        if (level_ >= Levels) {
            platform::Fatal("StateTree expression is deeper than its indent limit");
        }

        values_[level_] = value;
        for (uint32 paren = 0; paren < close; ++paren) {
            if (level_ == 0) {
                platform::Fatal("StateTree expression closes more than it opened");
            }

            --level_;
            values_[level_] =
                operands_[level_] == StateTreeExpressionOperand::Copy
                    ? values_[level_ + 1]
                    : combine(operands_[level_], values_[level_], values_[level_ + 1]);
            operands_[level_] = StateTreeExpressionOperand::Copy;
        }
    }

    // 넣은 항 전체의 값이다(넣은 것이 없으면 Value{}).
    Value Result() const noexcept {
        return values_[0];
    }

private:
    // 들여쓰기 상한 + 열린 괄호 하나다(UE는 편집기가 들여쓰기를 3까지 막아 +1 칸 — Rocks 컴파일은
    // 4까지 받는다).
    static constexpr uint32 Levels = StateTreeMaxExpressionIndent + 2;
    static_assert(static_cast<uint8>(StateTreeExpressionOperand::Copy) == 0,
                  "operands_ starts as Copy");

    StateTreeExpressionOperand operands_[Levels]{};
    Value values_[Levels]{};
    uint32 level_ = 0;
    bool first_ = true;
};

} // namespace rocks
