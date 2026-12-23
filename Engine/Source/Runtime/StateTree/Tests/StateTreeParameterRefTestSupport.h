#pragma once

#include "StateTreeLinkedParameterTestSupport.h"

#include <StateTree/StateTreeParameterRef.generated.h>
#include <StateTree/StateTreeParameterRef.h>
#include <StateTreeTestFixtures/ParameterRefCopyData.generated.h>
#include <StateTreeTestFixtures/ParameterRefCopyData.h>
#include <StateTreeTestFixtures/ParameterRefNodeData.generated.h>
#include <StateTreeTestFixtures/ParameterRefNodeData.h>

// 매개변수에 든 ref 시험 공용 도움이다(Docs/Design/StateTree 8.7절, SR4c2b): Subtree와 상태의
// 매개변수에 ref 하나를 두고, 부르는 쪽과 노드의 ref를 그 자리에 묶는다.
namespace rocks::state_tree_parameter_ref_test {

using namespace state_tree_linked_test;
using state_tree_fixture::ParameterRefCopyData;
using state_tree_fixture::ParameterRefNodeData;
using state_tree_parameter_test::AddGlobals;
using state_tree_parameter_test::BagValue;
using state_tree_parameter_test::ValueName;

inline constexpr int32 GlobalValue = 5;
inline constexpr int32 SourceValue = 9;

// ref 하나짜리 묶음이다. 멤버 이름과 경로는 int32 묶음과 같다(ValueName·BagValue).
inline bool MakeReferenceBag(ExecScene& exec, const StateTreeParameterRef& reference,
                             PropertyBag& out) noexcept {
    const TypeId type = GeneratedType<StateTreeParameterRef>::Id();
    const BagMember members[] = {{"Value", PropertyBagPropertyType::Struct, type}};
    return MakeBag(exec.scene.registry.Types(), exec.scene.env.allocator, members, out) &&
           out.SetStruct(ValueName, type, &reference).IsOk();
}

// state의 매개변수를 ref 하나로 두고 binding id를 준다(실패하면 빈 id).
inline Guid AddReference(ExecScene& exec, ObjectHandle state,
                         const StateTreeParameterRef& reference) noexcept {
    StateTreeState* data = exec.Get<StateTreeState>(state);
    PropertyBag bag;
    if (data == nullptr || !MakeReferenceBag(exec, reference, bag)) {
        return Guid{};
    }

    data->parameters = Move(bag);
    data->parametersId = exec.scene.NextId();
    return data->parametersId;
}

// state의 매개변수를 ref를 담은 struct 하나로 두고 binding id를 준다(실패하면 빈 id). ref의 경로는
// HeldReference다.
inline Guid AddHolder(ExecScene& exec, ObjectHandle state,
                      const ParameterRefNodeData& holder) noexcept {
    const TypeId type = GeneratedType<ParameterRefNodeData>::Id();
    const BagMember members[] = {{"Value", PropertyBagPropertyType::Struct, type}};
    StateTreeState* data = exec.Get<StateTreeState>(state);
    PropertyBag bag;
    if (data == nullptr ||
        !MakeBag(exec.scene.registry.Types(), exec.scene.env.allocator, members, bag) ||
        !bag.SetStruct(ValueName, type, &holder)) {
        return Guid{};
    }

    data->parameters = Move(bag);
    data->parametersId = exec.scene.NextId();
    return data->parametersId;
}

inline StateTreeBindingSegment HeldReference(ExecScene& exec) noexcept {
    return FieldSegment<ParameterRefNodeData>(exec, "reference");
}

// LinkedTree의 Sub 매개변수에 ref inner를 두고 Call에 binding id own을 준다. Root의 task Source가
// PropertyRefSourceData를, 전역 매개변수가 Value를 가진다. own은 아직 묶지 않았다.
struct ReferenceTree : LinkedTree {
    explicit ReferenceTree(
        const StateTreeParameterRef& reference = StateTreeParameterRef::To<int32>()) noexcept
        : source(scene.env.allocator) {
        source.result = SourceValue;
        globals = AddGlobals(*this, GlobalValue);
        inner = AddReference(*this, sub, reference);
        own = AddParametersId(*this, call);
        sourceTask = AddRefTask(*this, root, "Source", source);
        ready =
            ready && globals != Guid{} && inner != Guid{} && own != Guid{} && sourceTask != Guid{};
    }

    StateTreeBindingSegment SourceField(StringView name) noexcept {
        return FieldSegment<PropertyRefSourceData>(*this, name);
    }

    // from의 멤버 → 매개변수 target의 ref다.
    bool Point(const Guid& from, StateTreeBindingSegment segment, const Guid& target) noexcept {
        const StateTreeBindingSegment to[] = {BagValue()};
        return BindPath(*this, from, Segments(&segment, 1), target, Segments(to));
    }

    // 매개변수 from의 ref → PropertyRefData 노드 node의 ref name이다.
    bool Follow(const Guid& from, const Guid& node, StringView name = "count") noexcept {
        const StateTreeBindingSegment path[] = {BagValue()};
        const StateTreeBindingSegment to[] = {FieldSegment<PropertyRefData>(*this, name)};
        return BindPath(*this, from, Segments(path), node, Segments(to));
    }

    PropertyRefSourceData source;
    // Follow로 묶는 노드의 기본값이다.
    PropertyRefData target;
    Guid globals;
    Guid inner;
    Guid own;
    Guid sourceTask;
};

} // namespace rocks::state_tree_parameter_ref_test
