#pragma once

#include "StateTreeTestSupport.h"

#include <StateTree/StateTreePropertyBinding.generated.h>
#include <StateTree/StateTreePropertyBinding.h>
#include <StateTreeTestFixtures/BindingEvaluator.generated.h>
#include <StateTreeTestFixtures/BindingEvaluator.h>
#include <StateTreeTestFixtures/BindingTask.generated.h>
#include <StateTreeTestFixtures/BindingTask.h>
#include <StateTreeTestFixtures/BindingValues.generated.h>
#include <StateTreeTestFixtures/BindingValues.h>

// StateTree property binding 시험 공용 도움이다(Docs/Design/StateTree 7.10절): 필드 id 세그먼트로
// 에셋 binding을 더하고, BindingValues 트리를 짓고, template 복사 묶음을 읽는다.
namespace rocks::state_tree_binding_test {

using state_tree_fixture::BindingEvaluator;
using state_tree_fixture::BindingTask;
using state_tree_fixture::BindingValues;

// struct나 클래스 type의 필드 name의 id다(없으면 빈 값).
inline Guid FieldOf(state_tree_test::TreeScene& scene, TypeId type, StringView name) noexcept {
    auto lease = scene.registry.Types().AcquireValueType(type, TypeKind::Struct);
    if (!lease) {
        lease = scene.registry.Types().Acquire(type);
    }

    if (!lease) {
        return Guid{};
    }

    for (const FieldSchema& field : lease.Value().Schema().fields) {
        if (StringView(field.name.Data(), field.name.Size()) == name) {
            return field.id;
        }
    }

    return Guid{};
}

inline Guid ValuesField(state_tree_test::TreeScene& scene, StringView name) noexcept {
    return FieldOf(scene, GeneratedType<BindingValues>::Id(), name);
}

inline StateTreeBindingSegment Segment(Guid field, int32 index = StateTreeBindingNoIndex,
                                       TypeId instanced = TypeId{}) noexcept {
    StateTreeBindingSegment segment;
    segment.field = field;
    segment.arrayIndex = index;
    segment.instancedType = instanced;
    return segment;
}

// 트리에 binding 하나를 더한다(소스·대상 세그먼트는 위에서부터).
inline bool Bind(state_tree_test::TreeScene& scene, ObjectHandle tree, Guid sourceId,
                 Span<const StateTreeBindingSegment> source, Guid targetId,
                 Span<const StateTreeBindingSegment> target) noexcept {
    StateTree* data = scene.Get<StateTree>(tree);
    if (data == nullptr) {
        return false;
    }

    StateTreePropertyBinding binding(data->bindings.GetAllocator());
    binding.source.structId = sourceId;
    binding.target.structId = targetId;
    for (const StateTreeBindingSegment& segment : source) {
        if (!binding.source.segments.TryPushBack(segment)) {
            return false;
        }
    }

    for (const StateTreeBindingSegment& segment : target) {
        if (!binding.target.segments.TryPushBack(segment)) {
            return false;
        }
    }

    return data->bindings.TryPushBack(Move(binding)).IsOk();
}

// 한 단계 경로끼리 binding이다(소스·대상 멤버 이름은 BindingValues 멤버).
inline bool BindValues(state_tree_test::TreeScene& scene, ObjectHandle tree, Guid sourceId,
                       StringView sourceField, Guid targetId, StringView targetField) noexcept {
    const StateTreeBindingSegment source[] = {Segment(ValuesField(scene, sourceField))};
    const StateTreeBindingSegment target[] = {Segment(ValuesField(scene, targetField))};
    return Bind(scene, tree, sourceId, Span<const StateTreeBindingSegment>(source), targetId,
                Span<const StateTreeBindingSegment>(target));
}

// 시험 노드 T를 만들고 instance 기본값을 둔다(값은 빌드 동안 살아 있어야 한다).
template <class T, class Data>
ObjectHandle BindingNode(state_tree_test::TreeScene& scene, ObjectHandle tree, StringView name,
                         const Data* values) noexcept {
    const ObjectHandle node = scene.Node<T>(tree, name);
    T* data = scene.Get<T>(node);
    if (data == nullptr) {
        return {};
    }

    if (values != nullptr) {
        data->defaults = StateTreeInstanceDefaults::Of(*values);
    }

    return node;
}

template <class T>
Guid NodeId(state_tree_test::TreeScene& scene, ObjectHandle node) noexcept {
    const T* data = scene.Get<T>(node);
    return data != nullptr ? data->id : Guid{};
}

// 뿌리 상태 Root, evaluator E·Root task T가 있는 트리다(둘 다 values 기본값).
struct ValuesTree {
    ObjectHandle tree;
    ObjectHandle root;
    Guid evaluator;
    Guid task;
};

inline bool MakeValuesTree(state_tree_test::TreeScene& scene, uint64 id,
                           const BindingValues& source, const BindingValues& target,
                           ValuesTree& out) noexcept {
    out.tree = scene.Tree(id);
    out.root = scene.State(out.tree, "Root");
    if (out.tree.IsNull() || out.root.IsNull() || !scene.AddRoot(out.tree, out.root)) {
        return false;
    }

    const ObjectHandle evaluator = BindingNode<BindingEvaluator>(scene, out.tree, "E", &source);
    const ObjectHandle task = BindingNode<BindingTask>(scene, out.tree, "T", &target);
    out.evaluator = NodeId<BindingEvaluator>(scene, evaluator);
    out.task = NodeId<BindingTask>(scene, task);
    return scene.Add(out.tree, &StateTree::evaluators, evaluator) && scene.AddTask(out.root, task);
}

inline const StateTreeRuntimeNode& NodeOf(const StateTreeTemplate& templ, Guid id) noexcept {
    return templ.Node(templ.FindNode(id).value);
}

// 묶음의 복사들이다.
inline Span<const StateTreePropertyCopy> BatchCopies(const StateTreeTemplate& templ,
                                                     StateTreeIndex16 batch) noexcept {
    if (!batch.IsValid()) {
        return {};
    }

    const StateTreeCopyBatch& range = templ.CopyBatches()[batch.value];
    return templ.Copies().Slice(range.begin, static_cast<usize>(range.end - range.begin));
}

inline bool SameHandle(StateTreeDataHandle left, StateTreeDataHandle right) noexcept {
    return left.source == right.source && left.index == right.index;
}

} // namespace rocks::state_tree_binding_test
