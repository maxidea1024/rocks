#include "InstancedStaticMeshSlots.h"

#include <WorldIntegration/Components/InstancedStaticMeshComponent.h>

// 인스턴스 정적 메시의 navmesh 형상이다(Docs/Design/Navigation 13장, UE
// InstancedStaticMesh.cpp GetNavigationPerInstanceTransforms).
namespace rocks {

namespace {

// 바뀐 자리를 이만큼까지만 알린다. 더 많으면 모두 바뀐 것으로 알린다.
constexpr usize MaxNotedNavigationChanges = 1024;

} // namespace

bool InstancedStaticMeshComponent::IsNavigationRelevant() const noexcept {
    // disableCollision이면 body가 없으므로 Always일 때만 낸다.
    const bool exports =
        !disableCollision_ || NavigationGeometryExport() == NavigationGeometryExport::Always;
    return !perInstanceSmData_.IsEmpty() && exports && StaticMeshComponent::IsNavigationRelevant();
}

Result<void>
InstancedStaticMeshComponent::AppendNavigationInstances(Array<Transform>& out) const noexcept {
    if (!out.TryReserve(out.Size() + perInstanceSmData_.Size())) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    for (int32 index = 0; index < GetInstanceCount(); ++index) {
        const Transform world = InstanceWorldTransform(index);
        if (!IsEmptySlotScale(world.scale) && !out.TryPushBack(world)) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }
    }

    return Result<void>::Success();
}

Result<void> InstancedStaticMeshComponent::ReserveNavigationChanges(usize count) noexcept {
    navigationChanges_.Clear();
    // navigation이 따라가지 않으면 자리를 적지 않는다. 받는 쪽은 관여만 다시 본다.
    notesNavigationChanges_ =
        IsRegistered() && NavigationTrackTag() != 0 && count <= MaxNotedNavigationChanges;
    return notesNavigationChanges_ ? navigationChanges_.TryEnsureCapacity(count)
                                   : Result<void>::Success();
}

void InstancedStaticMeshComponent::NoteNavigationChange(int32 index) noexcept {
    // 확보한 용량 안이라 실패하지 않는다. 실패하면 모두 바뀐 것으로 알린다.
    if (notesNavigationChanges_ && !navigationChanges_.TryPushBack(InstanceWorldTransform(index))) {
        notesNavigationChanges_ = false;
    }
}

void InstancedStaticMeshComponent::SendNavigationChanges() noexcept {
    // 영향을 끈 메시(풀 등)는 알릴 것이 없다. 이 값이 바뀌면 그때 DataChanged가 간다.
    if (!CanEverAffectNavigation()) {
        return;
    }

    NotifyNavigationInstancesChanged(notesNavigationChanges_ ? navigationChanges_.View()
                                                             : Span<const Transform>());
    navigationChanges_.Clear();
}

} // namespace rocks
