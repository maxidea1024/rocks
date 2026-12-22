#pragma once

#include "StateTreeParameterTestSupport.h"

#include <Core/Move.h>
#include <StateTree/StateTreePropertyRef.generated.h>
#include <StateTree/StateTreePropertyRef.h>
#include <StateTree/StateTreePropertyReference.h>
#include <StateTreeTestFixtures/BindingUsageData.generated.h>
#include <StateTreeTestFixtures/BindingUsageData.h>
#include <StateTreeTestFixtures/PropertyRefBadData.generated.h>
#include <StateTreeTestFixtures/PropertyRefBadData.h>
#include <StateTreeTestFixtures/PropertyRefCondition.generated.h>
#include <StateTreeTestFixtures/PropertyRefCondition.h>
#include <StateTreeTestFixtures/PropertyRefData.generated.h>
#include <StateTreeTestFixtures/PropertyRefData.h>
#include <StateTreeTestFixtures/PropertyRefLine.generated.h>
#include <StateTreeTestFixtures/PropertyRefLine.h>
#include <StateTreeTestFixtures/PropertyRefNestedData.generated.h>
#include <StateTreeTestFixtures/PropertyRefNestedData.h>
#include <StateTreeTestFixtures/PropertyRefRequiredData.generated.h>
#include <StateTreeTestFixtures/PropertyRefRequiredData.h>
#include <StateTreeTestFixtures/PropertyRefSourceData.generated.h>
#include <StateTreeTestFixtures/PropertyRefSourceData.h>
#include <StateTreeTestFixtures/PropertyRefTask.generated.h>
#include <StateTreeTestFixtures/PropertyRefTask.h>
#include <StateTreeTestFixtures/TestContextEnum.generated.h>
#include <StateTreeTestFixtures/TestContextEnum.h>
#include <StateTreeTestFixtures/TestContextObject.generated.h>
#include <StateTreeTestFixtures/TestContextObject.h>
#include <StateTreeTestFixtures/TestContextValue.generated.h>
#include <StateTreeTestFixtures/TestContextValue.h>

// property ref 시험 공용 도움이다(Docs/Design/StateTree 8.7·8.8절, SR2c3): 콜백을 부르는 노드를
// 만들고, 이름으로 경로를 만들어 묶는다.
namespace rocks::state_tree_property_ref_test {

using namespace state_tree_parameter_test;
using state_tree_fixture::PropertyRefBadData;
using state_tree_fixture::PropertyRefCallback;
using state_tree_fixture::PropertyRefCondition;
using state_tree_fixture::PropertyRefData;
using state_tree_fixture::PropertyRefLine;
using state_tree_fixture::PropertyRefNestedData;
using state_tree_fixture::PropertyRefRequiredData;
using state_tree_fixture::PropertyRefSourceData;
using state_tree_fixture::PropertyRefTask;
using state_tree_fixture::TestCall;
using state_tree_fixture::TestContextEnum;
using state_tree_fixture::TestContextObject;
using state_tree_fixture::TestContextValue;

using Segments = Span<const StateTreeBindingSegment>;

// 콜백마다 call(context, node, 호출 종류)을 부르는 hook이다.
//
// 사용 예:
//   CallbackOf onTask([&](StateTreeExecutionContext& context, const StateTreeRuntimeNode& node,
//                         TestCall call) noexcept { ... });
template <class F>
class CallbackOf final : public PropertyRefCallback {
public:
    explicit CallbackOf(F call) noexcept : call_(Move(call)) {
    }

    void Call(StateTreeExecutionContext& context, const StateTreeRuntimeNode& node,
              TestCall call) noexcept override {
        call_(context, node, call);
    }

private:
    F call_;
};

template <class T>
StateTreeBindingSegment FieldSegment(ExecScene& exec, StringView name,
                                     int32 index = StateTreeBindingNoIndex) noexcept {
    return state_tree_binding_test::Segment(
        state_tree_binding_test::FieldOf(exec.scene, GeneratedType<T>::Id(), name), index);
}

// state(비면 전역 task)에 instance 기본값이 values인 ref task를 더하고 그 id를 준다(실패하면 빈
// id). values는 빌드 동안 살아 있어야 한다.
template <class Data>
Guid AddRefTask(ExecScene& exec, ObjectHandle state, StringView name, const Data& values,
                PropertyRefCallback* callback = nullptr) noexcept {
    const ObjectHandle node = exec.scene.Node<PropertyRefTask>(exec.tree, name);
    PropertyRefTask* task = exec.Get<PropertyRefTask>(node);
    if (task == nullptr) {
        return Guid{};
    }

    const bool added = state.IsNull() ? exec.scene.Add(exec.tree, &StateTree::globalTasks, node)
                                      : exec.scene.AddTask(state, node);
    if (!added) {
        return Guid{};
    }

    task->defaults = StateTreeInstanceDefaults::Of(values);
    task->callback = callback;
    return task->id;
}

template <class Data>
Guid AddRefCondition(ExecScene& exec, ObjectHandle state, StringView name, const Data& values,
                     PropertyRefCallback* callback = nullptr) noexcept {
    const ObjectHandle node = exec.scene.Node<PropertyRefCondition>(exec.tree, name);
    PropertyRefCondition* condition = exec.Get<PropertyRefCondition>(node);
    if (condition == nullptr || !exec.scene.AddEnterCondition(state, node)) {
        return Guid{};
    }

    condition->defaults = StateTreeInstanceDefaults::Of(values);
    condition->callback = callback;
    return condition->id;
}

inline bool BindPath(ExecScene& exec, Guid source, Segments from, Guid target,
                     Segments to) noexcept {
    return state_tree_binding_test::Bind(exec.scene, exec.tree, source, from, target, to);
}

// 노드 id의 instance 기본값이다(template 표).
template <class T>
const T& DefaultsOf(const StateTreeTemplate& templ, Guid id) noexcept {
    const StateTreeRuntimeNode& node = state_tree_binding_test::NodeOf(templ, id);
    const StateTreeInstanceValue& value =
        templ.InstanceTemplates()[node.InstanceTemplateIndex().value];
    if (value.Type().Id() != GeneratedType<T>::Id()) {
        platform::Fatal("Test instance has another type");
    }

    return *static_cast<const T*>(value.Data());
}

// 실행 중 노드 id의 instance다(없으면 nullptr).
template <class T>
T* InstanceOf(ExecRun& run, Guid id) noexcept {
    const StateTreeRuntimeNode& node = state_tree_binding_test::NodeOf(*run.data.Template(), id);
    return static_cast<T*>(run.data.GetMutable(node.InstanceDataHandle()));
}

} // namespace rocks::state_tree_property_ref_test
