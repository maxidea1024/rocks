#include <Meta/GeneratedType.h>
#include <World/Component.generated.h>
#include <World/Primitives/PrimitiveComponent.generated.h>
#include <World/SceneComponent.generated.h>
#include <WorldIntegration/Components/InstancedStaticMeshComponent.generated.h>
#include <WorldIntegration/Components/InstancedStaticMeshComponent.h>
#include <WorldIntegration/Components/InstancedStaticMeshInstanceData.generated.h>
#include <WorldIntegration/Components/MeshComponent.generated.h>
#include <WorldIntegration/Components/StaticMeshComponent.generated.h>

// 안정 인스턴스 id API다(Docs/Design/EngineRuntime 43.11절 CM6a2).
namespace rocks {

InstanceIdTable& InstancedStaticMeshComponent::MatchedIds() const noexcept {
    if (ids_.Count() != GetInstanceCount()) {
        // 무엇이 바뀌었는지 모르므로 렌더러에도 모두 새 인스턴스로 보낸다.
        ids_.Reset(GetInstanceCount());
        renderChanges_.NoteRebuilt(ids_.SlotCount());
    }

    return ids_;
}

Result<PrimitiveInstanceId>
InstancedStaticMeshComponent::GetInstanceId(int32 index) const noexcept {
    if (!IsValidInstance(index)) {
        return Result<PrimitiveInstanceId>::Failure(ErrorCode::InvalidArgument);
    }

    return Result<PrimitiveInstanceId>::Success(MatchedIds().IdAt(index));
}

Result<int32> InstancedStaticMeshComponent::FindInstance(PrimitiveInstanceId id) const noexcept {
    const int32 index = MatchedIds().Find(id);
    if (index == InstanceIdTable::InvalidIndex) {
        return Result<int32>::Failure(ErrorCode::StaleHandle);
    }

    return Result<int32>::Success(index);
}

Result<void>
InstancedStaticMeshComponent::RemoveInstancesById(Span<const PrimitiveInstanceId> ids) noexcept {
    Array<int32> indices(perInstanceSmData_.GetAllocator());
    if (auto reserved = indices.TryReserve(ids.Size()); !reserved) {
        return reserved;
    }

    for (const PrimitiveInstanceId id : ids) {
        auto index = FindInstance(id);
        if (!index) {
            return Result<void>::Failure(index.Error());
        }

        if (auto pushed = indices.TryPushBack(index.Value()); !pushed) {
            return pushed;
        }
    }

    return RemoveInstances(indices.View());
}

Result<void> InstancedStaticMeshComponent::UpdateInstanceTransformById(
    PrimitiveInstanceId id, const Transform& transform, bool worldSpace,
    TeleportMode teleport) noexcept {
    auto index = FindInstance(id);
    if (!index) {
        return Result<void>::Failure(index.Error());
    }

    return UpdateInstanceTransform(index.Value(), transform, worldSpace, teleport);
}

Result<void> InstancedStaticMeshComponent::SetCustomDataById(PrimitiveInstanceId id,
                                                             Span<const float> values) noexcept {
    auto index = FindInstance(id);
    if (!index) {
        return Result<void>::Failure(index.Error());
    }

    return SetCustomData(index.Value(), values);
}

Result<void> InstancedStaticMeshComponent::SetCustomDataValueById(PrimitiveInstanceId id,
                                                                  int32 dataIndex,
                                                                  float value) noexcept {
    auto index = FindInstance(id);
    if (!index) {
        return Result<void>::Failure(index.Error());
    }

    return SetCustomDataValue(index.Value(), dataIndex, value);
}

} // namespace rocks
