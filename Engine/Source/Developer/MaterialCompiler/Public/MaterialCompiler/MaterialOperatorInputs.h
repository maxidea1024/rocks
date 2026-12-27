#pragma once

#include <Base/Types.h>

namespace rocks::material {

enum class OperatorKind : uint8;

// Material.Operator의 연산이 받는 입력 수다.
struct MaterialOperatorInputs {
    // 이보다 적으면 번역하지 못한다(UE GetMaterialExpressionOperatorArity).
    uint8 minimum = 0;
    // 입력을 더 둘 수 있다(Add·Multiply — UE VariableInputsExpressionOperators).
    bool isVariable = false;
};

// kind의 입력 수다. 모르는 연산이면 0이다.
//
// 사용 예(핀을 지울 수 있는지):
//   const bool canDelete = inputs.Count() > MaterialOperatorInputsOf(kind).minimum;
ROCKS_MATERIALCOMPILER_API MaterialOperatorInputs
MaterialOperatorInputsOf(OperatorKind kind) noexcept;

} // namespace rocks::material
