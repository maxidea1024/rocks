#include "BakeFixedChoice.h"

#include "BakeContextTable.h"

#include <MaterialSchema/MaterialContextValue.h>

namespace rocks::bake_fixed_choice {

namespace {

using bake_material::BakeContextRule;
using bake_material::BakeContextSource;
using bake_material::BakeContextTable;
using bake_material::BakeMaterialStatus;
using material::IrOp;
using material::IrValue;

// 조건이 굽기 전체에서 한 값이면 참이고 chosen에 둔다.
bool FindCondition(const IrValue& condition, const BakeContextTable& table, bool& chosen) noexcept {
    if (condition.op != IrOp::Extern || condition.type.scalar != material::IrScalar::Bool ||
        condition.type.components != 1 || condition.operandCount != 0 ||
        condition.immediate[0] >= table.Size()) {
        return false;
    }

    const usize index = static_cast<usize>(condition.immediate[0]);
    const BakeContextRule& rule = table.Rule(index);
    if (rule.status != BakeMaterialStatus::Exact &&
        rule.status != BakeMaterialStatus::Approximate) {
        return false;
    }

    if (rule.source == BakeContextSource::Constant) {
        chosen = rule.constant[0] != 0.0f;
        return true;
    }

    if (rule.source == BakeContextSource::TypeDefault) {
        chosen = material::MaterialContextValues()[index].defaultValue.values[0] != 0.0f;
        return true;
    }

    return false;
}

} // namespace

} // namespace rocks::bake_fixed_choice

namespace rocks::bake_material {

Result<void> FindBakeFixedChoices(Span<const material::IrValue> values,
                                  const BakeContextTable& table,
                                  Array<BakeFixedChoice>& out) noexcept {
    constexpr uint32 SelectOperands = 3;
    out.Clear();
    if (table.Use() != BakeMaterialUse::Hlod) {
        return Result<void>::Success();
    }

    if (auto sized = out.TryResize(values.Size()); !sized) {
        return sized;
    }

    for (usize id = 0; id < values.Size(); ++id) {
        out[id] = BakeFixedChoice::None;
        const material::IrValue& value = values[id];
        const bool isChoice =
            value.op == material::IrOp::Select || value.op == material::IrOp::Branch;
        // 뒤 번호를 가리키는 피연산자는 닿음을 퍼뜨릴 때 계약 위반으로 남는다.
        if (!isChoice || value.operandCount != SelectOperands || value.operands[0] >= id) {
            continue;
        }

        bool chosen = false;
        if (bake_fixed_choice::FindCondition(values[value.operands[0]], table, chosen)) {
            out[id] = chosen ? BakeFixedChoice::WhenTrue : BakeFixedChoice::WhenFalse;
        }
    }

    return Result<void>::Success();
}

} // namespace rocks::bake_material
