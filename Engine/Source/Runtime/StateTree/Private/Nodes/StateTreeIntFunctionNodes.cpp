#include "StateTreeValuePropertyFunction.h"

#include <StateTree/PropertyFunctions/StateTreeAbsoluteIntPropertyFunction.h>
#include <StateTree/PropertyFunctions/StateTreeAddIntPropertyFunction.h>
#include <StateTree/PropertyFunctions/StateTreeDivideIntPropertyFunction.h>
#include <StateTree/PropertyFunctions/StateTreeIntCombinationPropertyFunctionInstanceData.generated.h>
#include <StateTree/PropertyFunctions/StateTreeInvertIntPropertyFunction.h>
#include <StateTree/PropertyFunctions/StateTreeMultiplyIntPropertyFunction.h>
#include <StateTree/PropertyFunctions/StateTreeSingleIntPropertyFunctionInstanceData.generated.h>
#include <StateTree/PropertyFunctions/StateTreeSubtractIntPropertyFunction.h>

// 정수 property function이다(UE StateTreeIntPropertyFunctions.cpp — Docs/Design/StateTree 11.5절).
// 넘치는 계산은 부호 없는 수로 해서 2의 보수로 돈다(SRD97).
namespace rocks {

namespace {

constexpr uint32 Bits(int32 value) noexcept {
    return static_cast<uint32>(value);
}

constexpr int32 Wrap(uint32 bits) noexcept {
    return static_cast<int32>(bits);
}

constexpr int32 Divide(int32 left, int32 right) noexcept {
    if (right == 0) {
        return 0;
    }

    // INT32_MIN / -1은 int32로 나타낼 수 없다.
    return right == -1 ? Wrap(0u - Bits(left)) : left / right;
}

} // namespace

Result<UniquePtr<StateTreeRuntimeNode>>
StateTreeAddIntPropertyFunction::CreateRuntimeNode(StateTreeBuildContext& context) const noexcept {
    return MakeStateTreeValuePropertyFunction<StateTreeIntCombinationPropertyFunctionInstanceData>(
        context, [](StateTreeIntCombinationPropertyFunctionInstanceData& data) noexcept {
            data.result = Wrap(Bits(data.left) + Bits(data.right));
        });
}

Result<UniquePtr<StateTreeRuntimeNode>> StateTreeSubtractIntPropertyFunction::CreateRuntimeNode(
    StateTreeBuildContext& context) const noexcept {
    return MakeStateTreeValuePropertyFunction<StateTreeIntCombinationPropertyFunctionInstanceData>(
        context, [](StateTreeIntCombinationPropertyFunctionInstanceData& data) noexcept {
            data.result = Wrap(Bits(data.left) - Bits(data.right));
        });
}

Result<UniquePtr<StateTreeRuntimeNode>> StateTreeMultiplyIntPropertyFunction::CreateRuntimeNode(
    StateTreeBuildContext& context) const noexcept {
    return MakeStateTreeValuePropertyFunction<StateTreeIntCombinationPropertyFunctionInstanceData>(
        context, [](StateTreeIntCombinationPropertyFunctionInstanceData& data) noexcept {
            data.result = Wrap(Bits(data.left) * Bits(data.right));
        });
}

Result<UniquePtr<StateTreeRuntimeNode>> StateTreeDivideIntPropertyFunction::CreateRuntimeNode(
    StateTreeBuildContext& context) const noexcept {
    return MakeStateTreeValuePropertyFunction<StateTreeIntCombinationPropertyFunctionInstanceData>(
        context, [](StateTreeIntCombinationPropertyFunctionInstanceData& data) noexcept {
            data.result = Divide(data.left, data.right);
        });
}

Result<UniquePtr<StateTreeRuntimeNode>> StateTreeInvertIntPropertyFunction::CreateRuntimeNode(
    StateTreeBuildContext& context) const noexcept {
    return MakeStateTreeValuePropertyFunction<StateTreeSingleIntPropertyFunctionInstanceData>(
        context, [](StateTreeSingleIntPropertyFunctionInstanceData& data) noexcept {
            data.result = Wrap(0u - Bits(data.input));
        });
}

Result<UniquePtr<StateTreeRuntimeNode>> StateTreeAbsoluteIntPropertyFunction::CreateRuntimeNode(
    StateTreeBuildContext& context) const noexcept {
    return MakeStateTreeValuePropertyFunction<StateTreeSingleIntPropertyFunctionInstanceData>(
        context, [](StateTreeSingleIntPropertyFunctionInstanceData& data) noexcept {
            data.result = data.input < 0 ? Wrap(0u - Bits(data.input)) : data.input;
        });
}

StateTreeInstanceDefaults StateTreeAddIntPropertyFunction::InstanceDefaults() const noexcept {
    return StateTreeInstanceDefaults::Of(instance);
}

StateTreeInstanceDefaults StateTreeSubtractIntPropertyFunction::InstanceDefaults() const noexcept {
    return StateTreeInstanceDefaults::Of(instance);
}

StateTreeInstanceDefaults StateTreeMultiplyIntPropertyFunction::InstanceDefaults() const noexcept {
    return StateTreeInstanceDefaults::Of(instance);
}

StateTreeInstanceDefaults StateTreeDivideIntPropertyFunction::InstanceDefaults() const noexcept {
    return StateTreeInstanceDefaults::Of(instance);
}

StateTreeInstanceDefaults StateTreeInvertIntPropertyFunction::InstanceDefaults() const noexcept {
    return StateTreeInstanceDefaults::Of(instance);
}

StateTreeInstanceDefaults StateTreeAbsoluteIntPropertyFunction::InstanceDefaults() const noexcept {
    return StateTreeInstanceDefaults::Of(instance);
}

} // namespace rocks
