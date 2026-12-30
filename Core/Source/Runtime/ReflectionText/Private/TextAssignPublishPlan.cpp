#include "TextAssignInternal.h"

#include <Core/Containers/HashMap.h>
#include <Object/ObjectBatchPublish.h>

// 게시된 객체 대상의 묶음 게시 구간에 넘길 새 대상 재확인 목록과 간선 변경 목록이다(리플렉션
// B9i3c2–c4·B9i5 — Docs/Design/ReflectionExtensions.ko.md 10.2절).
namespace rocks::reflection_text::detail {

Result<void> PlanBatchPublish(AssignmentState& state, Array<BatchTargetCheck>& targets,
                              Array<BatchEdgeChange>& edges) noexcept {
    usize targetCount = state.pins.Size() + state.references.Size();
    usize edgeCount = state.references.Size();
    for (usize index = 0; index < state.containers.Size(); ++index) {
        const PreparedReferences& stage = state.containers[index]->stage;
        targetCount += stage.Current().Size();
        edgeCount += stage.Previous().Size() + stage.Current().Size();
    }

    for (usize index = 0; index < state.elements.Size(); ++index) {
        const PreparedStructElements& stage = state.elements[index]->stage;
        targetCount += stage.AddedReferences().Size();
        edgeCount += stage.RemovedReferences().Size() + stage.AddedReferences().Size();
    }

    if (auto reserved = targets.TryReserve(targetCount); !reserved) {
        return reserved;
    }

    if (auto reserved = edges.TryReserve(edgeCount); !reserved) {
        return reserved;
    }

    HashMap<ObjectHandle, usize> counts(state.allocator);
    for (usize index = 0; index < state.containers.Size(); ++index) {
        if (auto appended =
                AppendReferenceChanges(state.containers[index]->stage, counts, targets, edges);
            !appended) {
            return appended;
        }
    }

    // 원소 지우기는 지운 원소 안 참조마다 {참조, null}, 원소 추가는 남는 추가 원소 안 참조마다
    // 재확인과 {null, 참조}다(기대 타입은 쓸 때 정적 대조했다 — 여기서는 생존만 본다).
    for (usize index = 0; index < state.elements.Size(); ++index) {
        const PreparedStructElements& stage = state.elements[index]->stage;
        for (const ObjectHandle removed : stage.RemovedReferences()) {
            (void)edges.TryPushBack(BatchEdgeChange{removed, ObjectHandle{}});
        }

        for (const ObjectHandle added : stage.AddedReferences()) {
            (void)targets.TryPushBack(BatchTargetCheck{added, nullptr});
            (void)edges.TryPushBack(BatchEdgeChange{ObjectHandle{}, added});
        }
    }

    // Weak 고정은 생존만, 참조 단위의 새 대상은 자리의 C++ 대상 타입까지 본다. 컨테이너 단위의
    // 고정은 GC만 막는다 — 새로 들어오는 원소는 위에서 검사하고, 사본에서 다시 빠진 대상(
    // `group=/a` 뒤 `group=`)은 검사하지 않는다(리플렉션 B9i 리뷰 반영).
    for (usize index = 0; index < state.pins.Size(); ++index) {
        bool container = false;
        for (usize unit = 0; unit < state.containers.Size() && !container; ++unit) {
            container = state.pinOwners[index] == state.containers[unit].Get();
        }

        if (!container) {
            (void)targets.TryPushBack(BatchTargetCheck{state.pins[index].Handle(), nullptr});
        }
    }

    for (usize index = 0; index < state.references.Size(); ++index) {
        const ReferenceUnit& unit = *state.references[index];
        if (!unit.target.IsNull()) {
            (void)targets.TryPushBack(BatchTargetCheck{unit.target, unit.prepared.TargetType()});
        }

        (void)edges.TryPushBack(BatchEdgeChange{unit.previous, unit.target});
    }

    return Result<void>::Success();
}

} // namespace rocks::reflection_text::detail
