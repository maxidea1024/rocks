#include "InstancedStaticMeshSlots.h"

#include <WorldIntegration/Components/InstancedStaticMeshComponent.h>

// 인스턴스 정적 메시의 navmesh 형상이다(Docs/Design/Navigation 13장, UE
// InstancedStaticMesh.cpp GetNavigationPerInstanceTransforms).
namespace rocks {

bool InstancedStaticMeshComponent::IsNavigationRelevant() const noexcept {
    return !perInstanceSmData_.IsEmpty() && !disableCollision_ &&
           StaticMeshComponent::IsNavigationRelevant();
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

} // namespace rocks
