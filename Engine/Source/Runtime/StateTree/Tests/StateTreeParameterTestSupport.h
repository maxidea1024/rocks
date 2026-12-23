#pragma once

#include "StateTreeBindingTestSupport.h"
#include "StateTreeExecTestSupport.h"
#include "StateTreeBagTestSupport.h"

#include <StateTree/StateTreeCompactParameters.h>
#include <StateTreeTestFixtures/TestTaskInstanceData.generated.h>
#include <StateTreeTestFixtures/TestTaskInstanceData.h>

// 전역·상태 매개변수가 있는 probe 트리 도움이다(Docs/Design/StateTree 8.8절 SR2c2): int32 멤버
// Value 하나짜리 묶음을 에셋에 두고, 그 멤버와 probe instance 멤버를 묶는다.
namespace rocks::state_tree_parameter_test {

using state_tree_exec_test::ExecRun;
using state_tree_exec_test::ExecScene;

inline constexpr StringView ValueName = "Value";

// int32 멤버 Value 하나짜리 묶음이다.
inline bool MakeValueBag(ExecScene& exec, int32 value, PropertyBag& out) noexcept {
    const BagMember members[] = {{"Value", PropertyBagPropertyType::Int32}};
    return MakeBag(exec.scene.registry.Types(), exec.scene.env.allocator, members, out) &&
           out.SetInt64(ValueName, value).IsOk();
}

// 묶음의 Value 멤버 경로다.
inline StateTreeBindingSegment BagValue() noexcept {
    return state_tree_binding_test::Segment(BagField(0));
}

// probe instance(TestTaskInstanceData)의 멤버 경로다.
inline StateTreeBindingSegment ProbeField(ExecScene& exec, StringView name) noexcept {
    return state_tree_binding_test::Segment(state_tree_binding_test::FieldOf(
        exec.scene, GeneratedType<state_tree_fixture::TestTaskInstanceData>::Id(), name));
}

inline bool Link(ExecScene& exec, Guid source, StateTreeBindingSegment from, Guid target,
                 StateTreeBindingSegment to) noexcept {
    return state_tree_binding_test::Bind(exec.scene, exec.tree, source,
                                         Span<const StateTreeBindingSegment>(&from, 1), target,
                                         Span<const StateTreeBindingSegment>(&to, 1));
}

// 매개변수 source의 Value → probe 노드의 value다.
inline bool FeedNode(ExecScene& exec, Guid source, Guid node) noexcept {
    return Link(exec, source, BagValue(), node, ProbeField(exec, "value"));
}

// 매개변수 source의 Value → 매개변수 target의 Value다.
inline bool FeedParameters(ExecScene& exec, Guid source, Guid target) noexcept {
    return Link(exec, source, BagValue(), target, BagValue());
}

// 트리의 전역 매개변수를 기본값 value로 두고 그 binding id를 준다(실패하면 빈 id).
inline Guid AddGlobals(ExecScene& exec, int32 value) noexcept {
    StateTree* tree = exec.Get<StateTree>(exec.tree);
    PropertyBag bag;
    if (tree == nullptr || !MakeValueBag(exec, value, bag)) {
        return Guid{};
    }

    tree->parameters = Move(bag);
    tree->parametersId = exec.scene.NextId();
    return tree->parametersId;
}

// 상태 매개변수를 기본값 value로 두고 그 binding id를 준다(실패하면 빈 id).
inline Guid AddParameters(ExecScene& exec, ObjectHandle state, int32 value) noexcept {
    StateTreeState* data = exec.Get<StateTreeState>(state);
    PropertyBag bag;
    if (data == nullptr || !MakeValueBag(exec, value, bag)) {
        return Guid{};
    }

    data->parameters = Move(bag);
    data->parametersId = exec.scene.NextId();
    return data->parametersId;
}

template <class T>
Guid IdOf(ExecScene& exec, ObjectHandle node) noexcept {
    return state_tree_binding_test::NodeId<T>(exec.scene, node);
}

inline int64 ValueOf(const PropertyBag& bag) noexcept {
    auto value = bag.GetInt64(ValueName);
    if (!value) {
        platform::Fatal("Test parameters have no Value member");
    }

    return value.Value();
}

// 활성 상태 name의 매개변수 Value다(활성이 아니면 Fatal).
inline int64 ActiveValue(ExecRun& run, StringView name) noexcept {
    const StateTreeTemplate& templ = *run.data.Template();
    const StateTreeStateHandle state = state_tree_exec_test::StateNamed(templ, name);
    void* slot = run.data.GetMutable(templ.States()[state.index].parameterDataHandle);
    if (slot == nullptr) {
        platform::Fatal("Test state is not active");
    }

    return ValueOf(static_cast<const StateTreeCompactParameters*>(slot)->parameters);
}

} // namespace rocks::state_tree_parameter_test
