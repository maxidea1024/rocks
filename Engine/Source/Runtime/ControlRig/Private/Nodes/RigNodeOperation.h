#pragma once

#include "RigNodeTable.h"
#include "RigNumbers.h"

// 성분마다 같은 계산을 하는 노드의 함수를 만든다. Operation은 Float(bool& isInvalid, double…)을
// 갖고, 정수도 받으면 Int(bool& isInvalid, int32…)를 갖는다. 계산할 수 없으면 isInvalid를 참으로
// 한다. 그때 결과는 전체가 0이다.
namespace rocks::rig_nodes {

inline void WriteInt(RigNodeContext& context, int32 value, bool isInvalid,
                     const RigValueSlot& target) noexcept {
    if (isInvalid) {
        context.Fail(RigNodeError::InvalidValue);
        return;
    }

    target.Get<int32>() = value;
}

// 정수의 넘침은 2의 보수로 감는다.
constexpr int32 WrapInt(uint32 value) noexcept {
    return static_cast<int32>(value);
}

template <typename Operation>
void EvaluateUnary(RigNodeContext& context, const void*, Inputs inputs, Outputs outputs) noexcept {
    bool isInvalid = false;
    if constexpr (requires { Operation::Int(isInvalid, int32()); }) {
        if (inputs[0].Type() == RigValueType::Int) {
            const int32 result = Operation::Int(isInvalid, inputs[0].Get<int32>());
            WriteInt(context, result, isInvalid, outputs[0]);
            return;
        }
    }

    RigNumbers numbers = ReadNumbers(inputs[0]);
    for (uint32 index = 0; index < numbers.count; ++index) {
        numbers.values[index] = Operation::Float(isInvalid, numbers.values[index]);
    }

    WriteNumbers(context, numbers, isInvalid, outputs[0]);
}

template <typename Operation>
void EvaluateBinary(RigNodeContext& context, const void*, Inputs inputs, Outputs outputs) noexcept {
    bool isInvalid = false;
    if constexpr (requires { Operation::Int(isInvalid, int32(), int32()); }) {
        if (inputs[0].Type() == RigValueType::Int) {
            const int32 result =
                Operation::Int(isInvalid, inputs[0].Get<int32>(), inputs[1].Get<int32>());
            WriteInt(context, result, isInvalid, outputs[0]);
            return;
        }
    }

    RigNumbers numbers = ReadNumbers(inputs[0]);
    const RigNumbers other = ReadNumbers(inputs[1]);
    for (uint32 index = 0; index < numbers.count; ++index) {
        numbers.values[index] =
            Operation::Float(isInvalid, numbers.values[index], other.values[index]);
    }

    WriteNumbers(context, numbers, isInvalid, outputs[0]);
}

} // namespace rocks::rig_nodes
