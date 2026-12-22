#pragma once

#include "StateTreeLinkedTestSupport.h"

// 연결 상태의 매개변수 시험 공용 도움이다(Docs/Design/StateTree 10.9절, SR4c2a): int32 멤버
// Value·Speed 묶음을 Subtree와 연결 상태에 둔다.
namespace rocks::state_tree_linked_test {

using state_tree_parameter_test::BagField;
using state_tree_parameter_test::BagMember;
using state_tree_parameter_test::MakeBag;
using state_tree_parameter_test::ValueOf;

inline constexpr StringView SpeedName = "Speed";
// Value·Speed 서술의 id다.
inline constexpr Guid ValueId = BagField(0);
inline constexpr Guid SpeedId = BagField(1);

// state의 매개변수를 {Value, Speed}로 두고 binding id를 준다(실패하면 빈 id).
inline Guid AddPair(ExecScene& exec, ObjectHandle state, int32 value, int32 speed) noexcept {
    const BagMember members[] = {{"Value", PropertyBagPropertyType::Int32},
                                 {"Speed", PropertyBagPropertyType::Int32}};
    StateTreeState* data = exec.Get<StateTreeState>(state);
    PropertyBag bag;
    if (data == nullptr ||
        !MakeBag(exec.scene.registry.Types(), exec.scene.env.allocator, members, bag) ||
        !bag.SetInt64(state_tree_parameter_test::ValueName, value) ||
        !bag.SetInt64(SpeedName, speed)) {
        return Guid{};
    }

    data->parameters = Move(bag);
    data->parametersId = exec.scene.NextId();
    return data->parametersId;
}

// 연결 상태에 값은 두지 않고 binding id만 준다.
inline Guid AddParametersId(ExecScene& exec, ObjectHandle state) noexcept {
    StateTreeState* data = exec.Get<StateTreeState>(state);
    if (data == nullptr) {
        return Guid{};
    }

    data->parametersId = exec.scene.NextId();
    return data->parametersId;
}

inline bool Override(ExecScene& exec, ObjectHandle state, Guid id) noexcept {
    StateTreeState* data = exec.Get<StateTreeState>(state);
    return data != nullptr && data->parameterOverrides.TryPushBack(id).IsOk();
}

} // namespace rocks::state_tree_linked_test
