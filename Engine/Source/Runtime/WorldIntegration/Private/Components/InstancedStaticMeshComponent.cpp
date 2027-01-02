#include <Base/Compiler.h>
#include <Base/NumericLimits.h>
#include <ContentHashing/PlacementHasher.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Math/BoxSphereBounds.h>
#include <Meta/GeneratedType.h>
#include <World/Actor.generated.h>
#include <World/Component.generated.h>
#include <World/Primitives/PrimitiveComponent.generated.h>
#include <World/SceneComponent.generated.h>
#include <World/World.h>
#include <World/WorldLog.h>
#include <WorldIntegration/Components/InstancedStaticMeshComponent.generated.h>
#include <WorldIntegration/Components/InstancedStaticMeshComponent.h>
#include <WorldIntegration/Components/InstancedStaticMeshInstanceData.generated.h>
#include <WorldIntegration/Components/InstancedStaticMeshInstances.h>
#include <WorldIntegration/Components/MeshComponent.generated.h>
#include <WorldIntegration/Components/StaticMeshComponent.generated.h>

#include "InstancedRenderPayload.h"

// 인스턴스 정적 메시 컴포넌트다(Docs/Design/EngineRuntime 43장 CM6a1): 인스턴스 데이터·API·
// 알림·bounds. 겹침 질의는 InstancedStaticMeshQueries.cpp, 인스턴스 body는
// InstancedStaticMeshPhysics.cpp, 안정 id는 InstancedStaticMeshIds.cpp, 렌더러에 보낼 값은
// InstancedStaticMeshRender.cpp다.
namespace rocks {

namespace {

constexpr LogCategory LogInstancedStaticMesh{"WorldIntegration.InstancedStaticMesh"};
// 진단 이름이다(43.2절 — custom data 길이 어긋남, 잘못된 인스턴스 변환).
constexpr char DiagInstancedStaticMeshCustomDataSize[] = "InstancedStaticMeshCustomDataSize";
constexpr char DiagInstancedStaticMeshInstanceTransform[] = "InstancedStaticMeshInstanceTransform";
// 인스턴스 번호는 int32다(UE와 같다).
constexpr usize MaxInstanceCount = static_cast<usize>(NumericLimits<int32>::Max());

// 확보한 용량 안의 변경은 실패하지 않는다. 실패하면 확보 계산이 틀린 것이다.
void RequireReserved(const Result<void>& result) noexcept {
    if (!result) {
        Log::Fatal(LogInstancedStaticMesh,
                   "InstancedStaticMeshComponent changed data beyond the reserved capacity");
    }
}

bool AllFinite(Span<const float> values) noexcept {
    for (const float value : values) {
        if (!math::IsFinite(value)) {
            return false;
        }
    }

    return true;
}

bool SameBounds(const ComponentBounds& left, const ComponentBounds& right) noexcept {
    return left.origin == right.origin && left.boxExtent == right.boxExtent &&
           left.sphereRadius == right.sphereRadius;
}

} // namespace

InstancedStaticMeshComponent::InstancedStaticMeshComponent(Allocator& allocator) noexcept
    : StaticMeshComponent(allocator), perInstanceSmData_(allocator),
      perInstanceSmCustomData_(allocator), perInstanceRandoms_(allocator), updates_(allocator),
      navigationChanges_(allocator), ids_(allocator), renderChanges_(allocator),
      listeners_(allocator), instanceBodies_(allocator), instanceGeometry_(allocator),
      instanceTriangleMaterials_(allocator), instanceTriangleMasks_(allocator) {
    // UE 생성자(ISM.cpp:2354–2373): Movable(기반 기본값과 같다), 겹침은 인스턴스마다.
    SetMultiBodyOverlap(true);
}

// --- 인스턴스 ---

Result<int32> InstancedStaticMeshComponent::AddInstance(const Transform& transform,
                                                        bool worldSpace) noexcept {
    CheckNotNotifying();
    const Transform local = ToLocal(transform, worldSpace);
    const usize count = perInstanceSmData_.Size();
    if (!transform.IsValid() || !local.IsValid() || count >= MaxInstanceCount) {
        return Result<int32>::Failure(ErrorCode::InvalidArgument);
    }

    const usize floats = static_cast<usize>(numCustomDataFloats_);
    if (auto reserved = perInstanceSmData_.TryEnsureCapacity(count + 1); !reserved) {
        return Result<int32>::Failure(reserved.Error());
    }

    if (auto reserved = perInstanceSmCustomData_.TryEnsureCapacity((count + 1) * floats);
        !reserved) {
        return Result<int32>::Failure(reserved.Error());
    }

    if (auto reserved = ReserveRandoms(count + 1); !reserved) {
        return Result<int32>::Failure(reserved.Error());
    }

    if (auto reserved = ReserveUpdates(1); !reserved) {
        return Result<int32>::Failure(reserved.Error());
    }

    if (auto reserved = MatchedIds().TryReserveAdd(1); !reserved) {
        return Result<int32>::Failure(reserved.Error());
    }

    if (auto reserved = ReserveRenderChanges(count + 1); !reserved) {
        return Result<int32>::Failure(reserved.Error());
    }

    if (auto reserved = ReserveInstanceBodies(static_cast<int32>(count + 1)); !reserved) {
        return Result<int32>::Failure(reserved.Error());
    }

    if (auto reserved = ReserveInstanceStates(static_cast<int32>(count + 1)); !reserved) {
        return Result<int32>::Failure(reserved.Error());
    }

    if (auto reserved = ReserveNavigationChanges(1); !reserved) {
        return Result<int32>::Failure(reserved.Error());
    }

    InstancedStaticMeshInstanceData data;
    data.transform = local;
    RequireReserved(perInstanceSmData_.TryPushBack(data));
    RequireReserved(perInstanceSmCustomData_.TryResize((count + 1) * floats));
    AddRandom(count);
    const PrimitiveInstanceId id = ids_.Add();
    NoteInstancesPlaced();
    OnInstanceGeometryChanged();
    const int32 index = static_cast<int32>(count);
    NoteNavigationChange(index);
    SendNavigationChanges();
    Push(InstanceIndexUpdateType::Added, index, -1, TeleportMode::None, id);
    Dispatch();
    return Result<int32>::Success(index);
}

Result<void> InstancedStaticMeshComponent::AddInstances(Span<const Transform> transforms,
                                                        bool worldSpace,
                                                        Array<int32>* indices) noexcept {
    CheckNotNotifying();
    const usize count = perInstanceSmData_.Size();
    if (transforms.Size() > MaxInstanceCount - count) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    for (const Transform& transform : transforms) {
        if (!transform.IsValid() || !ToLocal(transform, worldSpace).IsValid()) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }
    }

    const usize total = count + transforms.Size();
    const usize floats = static_cast<usize>(numCustomDataFloats_);
    if (auto reserved = perInstanceSmData_.TryEnsureCapacity(total); !reserved) {
        return reserved;
    }

    if (auto reserved = perInstanceSmCustomData_.TryEnsureCapacity(total * floats); !reserved) {
        return reserved;
    }

    if (auto reserved = ReserveRandoms(total); !reserved) {
        return reserved;
    }

    if (indices != nullptr) {
        if (auto reserved = indices->TryEnsureCapacity(indices->Size() + transforms.Size());
            !reserved) {
            return reserved;
        }
    }

    if (auto reserved = ReserveUpdates(1); !reserved) {
        return reserved;
    }

    if (auto reserved = MatchedIds().TryReserveAdd(static_cast<int32>(transforms.Size()));
        !reserved) {
        return reserved;
    }

    if (auto reserved = ReserveRenderChanges(total); !reserved) {
        return reserved;
    }

    if (auto reserved = ReserveInstanceBodies(static_cast<int32>(total)); !reserved) {
        return reserved;
    }

    if (auto reserved = ReserveInstanceStates(static_cast<int32>(total)); !reserved) {
        return reserved;
    }

    if (auto reserved = ReserveNavigationChanges(transforms.Size()); !reserved) {
        return reserved;
    }

    // UE AddInstancesInternal(:3750·:3781–3785): 인스턴스마다 그때의 컴포넌트 변환으로 바꿔 더한 뒤
    // 통지한다(알림 안에서 컴포넌트를 옮기면 뒤 인스턴스는 새 변환 기준이다 — 43.3절).
    for (const Transform& transform : transforms) {
        const usize at = perInstanceSmData_.Size();
        InstancedStaticMeshInstanceData data;
        data.transform = ToLocal(transform, worldSpace);
        RequireReserved(perInstanceSmData_.TryPushBack(data));
        RequireReserved(perInstanceSmCustomData_.TryResize((at + 1) * floats));
        AddRandom(at);
        if (indices != nullptr) {
            RequireReserved(indices->TryPushBack(static_cast<int32>(at)));
        }

        const PrimitiveInstanceId id = ids_.Add();
        NoteInstancesPlaced();
        OnInstanceGeometryChanged();
        NoteNavigationChange(static_cast<int32>(at));
        Push(InstanceIndexUpdateType::Added, static_cast<int32>(at), -1, TeleportMode::None, id);
        Dispatch();
    }

    SendNavigationChanges();
    return Result<void>::Success();
}

void InstancedStaticMeshComponent::SetSupportRemoveAtSwap(bool support) noexcept {
    CheckNotNotifying();
    supportRemoveAtSwap_ = support;
}

Result<void> InstancedStaticMeshComponent::ReserveInstances(int32 count) noexcept {
    CheckNotNotifying();
    if (count < 0) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const usize instances = static_cast<usize>(count);
    if (auto reserved = perInstanceSmData_.TryReserve(instances); !reserved) {
        return reserved;
    }

    if (auto reserved = perInstanceSmCustomData_.TryReserve(
            instances * static_cast<usize>(numCustomDataFloats_));
        !reserved) {
        return reserved;
    }

    if (auto reserved = ReserveRandoms(instances); !reserved) {
        return reserved;
    }

    // 가장 큰 묶음(RemoveAt — Removed 하나 + 당긴 인스턴스마다 Relocated)을 담는다.
    if (auto reserved = updates_.TryReserve(instances + 1); !reserved) {
        return reserved;
    }

    if (count > GetInstanceCount()) {
        if (auto reserved = MatchedIds().TryReserveAdd(count - GetInstanceCount()); !reserved) {
            return reserved;
        }
    }

    if (auto reserved = ReserveRenderChanges(instances); !reserved) {
        return reserved;
    }

    if (auto reserved = ReserveInstanceBodies(count); !reserved) {
        return reserved;
    }

    return ReserveInstanceStates(count);
}

Result<void>
InstancedStaticMeshComponent::SetInstances(InstancedStaticMeshInstances&& instances) noexcept {
    CheckNotNotifying();
    // 값 검사는 Assign이 했다.
    if (auto reserved = ReserveInstanceStates(instances.Count()); !reserved) {
        return reserved;
    }

    const bool layoutChanged = numCustomDataFloats_ != instances.numCustomDataFloats_;
    perInstanceSmData_ = Move(instances.instances_);
    perInstanceSmCustomData_ = Move(instances.customData_);
    perInstanceRandoms_ = Move(instances.randoms_);
    numCustomDataFloats_ = instances.numCustomDataFloats_;
    ids_.Reset(GetInstanceCount());
    NoteInstancesPlaced();
    OnInstanceGeometryChanged();
    hasPreparedBounds_ = instances.hasBounds_;
    preparedMeshBounds_ = instances.meshBounds_;
    preparedLocalBounds_ = instances.localBounds_;
    largestInstanceScale_ = instances.largestScale_;
    const SharedPtr<const render::RenderInstancePayload> prepared = Move(instances.payload_);
    // 옮기고 남은 것은 빈 묶음이다.
    instances.numCustomDataFloats_ = 0;
    instances.hasBounds_ = false;
    instances.largestScale_ = 0.0f;
    NotifyRebuilt(layoutChanged, prepared, instances.preparedSeed_);
    return Result<void>::Success();
}

Result<void> InstancedStaticMeshComponent::RemoveInstance(int32 index) noexcept {
    CheckNotNotifying();
    if (!IsValidInstance(index)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (auto reserved = ReserveUpdates(RemoveUpdateCount(index)); !reserved) {
        return reserved;
    }

    if (auto prepared = MatchedIds().TryPrepareRemove(); !prepared) {
        return prepared;
    }

    if (auto reserved = ReserveNavigationChanges(2); !reserved) {
        return reserved;
    }

    NoteInstancesRemoving();
    RemoveOne(index);
    SendNavigationChanges();
    return Result<void>::Success();
}

Result<void> InstancedStaticMeshComponent::RemoveInstances(Span<const int32> indices) noexcept {
    CheckNotNotifying();
    if (indices.IsEmpty()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    Array<int32> sorted(perInstanceSmData_.GetAllocator());
    if (auto copied = sorted.TryAppend(indices); !copied) {
        return copied;
    }

    // UE RemoveInstances(:4172): 큰 번호부터 지워 앞 번호가 바뀌지 않게 한다.
    sorted.Sort([](int32 left, int32 right) noexcept { return left > right; });
    usize updates = 0;
    for (usize at = 0; at < sorted.Size(); ++at) {
        const int32 index = sorted[at];
        if (!IsValidInstance(index) || (at > 0 && sorted[at - 1] == index)) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }
    }

    // 지우기마다 남은 수가 줄므로 처음 수 기준의 가장 큰 묶음이면 충분하다.
    for (const int32 index : sorted) {
        const usize needed = RemoveUpdateCount(index);
        updates = needed > updates ? needed : updates;
    }

    if (auto reserved = ReserveUpdates(updates); !reserved) {
        return reserved;
    }

    if (auto prepared = MatchedIds().TryPrepareRemove(); !prepared) {
        return prepared;
    }

    if (auto reserved = ReserveNavigationChanges(sorted.Size() * 2); !reserved) {
        return reserved;
    }

    NoteInstancesRemoving();
    for (const int32 index : sorted) {
        RemoveOne(index);
    }

    SendNavigationChanges();
    return Result<void>::Success();
}

Result<void> InstancedStaticMeshComponent::ClearInstances() noexcept {
    CheckNotNotifying();
    if (auto reserved = ReserveUpdates(1); !reserved) {
        return reserved;
    }

    // UE ClearInstances(:4800–4835): 지우기 전 수 − 1을 번호로 보낸다(0개여도 보낸다).
    const int32 last = GetInstanceCount() - 1;
    NoteInstancesRemoving();
    perInstanceSmData_.Clear();
    perInstanceSmCustomData_.Clear();
    perInstanceRandoms_.Clear();
    ids_.Reset(0);
    OnInstanceGeometryChanged();
    NotifyNavigationDataChanged();
    Push(InstanceIndexUpdateType::Cleared, last);
    Dispatch();
    return Result<void>::Success();
}

Result<Transform>
InstancedStaticMeshComponent::GetInstanceTransform(int32 index, bool worldSpace) const noexcept {
    if (!IsValidInstance(index)) {
        return Result<Transform>::Failure(ErrorCode::InvalidArgument);
    }

    if (!worldSpace) {
        return Result<Transform>::Success(perInstanceSmData_[static_cast<usize>(index)].transform);
    }

    // body 자리와 같은 계산이다(InstancedStaticMeshPhysics.cpp).
    return Result<Transform>::Success(InstanceWorldTransform(index));
}

Result<void> InstancedStaticMeshComponent::UpdateInstanceTransform(int32 index,
                                                                   const Transform& transform,
                                                                   bool worldSpace,
                                                                   TeleportMode teleport) noexcept {
    CheckNotNotifying();
    const Transform local = ToLocal(transform, worldSpace);
    if (!IsValidInstance(index) || !transform.IsValid() || !local.IsValid()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (auto reserved = ReserveUpdates(1); !reserved) {
        return reserved;
    }

    if (auto reserved = ReserveNavigationChanges(2); !reserved) {
        return reserved;
    }

    NoteNavigationChange(index);
    perInstanceSmData_[static_cast<usize>(index)].transform = local;
    NoteNavigationChange(index);
    NoteInstancesPlaced();
    OnInstanceGeometryChanged();
    SendNavigationChanges();
    Push(InstanceIndexUpdateType::TransformChanged, index, -1, teleport, MatchedIds().IdAt(index));
    Dispatch();
    return Result<void>::Success();
}

Result<void> InstancedStaticMeshComponent::BatchUpdateInstancesTransforms(
    int32 start, Span<const Transform> transforms, bool worldSpace,
    TeleportMode teleport) noexcept {
    CheckNotNotifying();
    // UE(:4469): 첫·끝 번호가 모두 있어야 한다(빈 입력은 끝 번호가 없다).
    if (transforms.IsEmpty() || !IsValidInstance(start) ||
        transforms.Size() > perInstanceSmData_.Size() - static_cast<usize>(start)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    for (const Transform& transform : transforms) {
        if (!transform.IsValid() || !ToLocal(transform, worldSpace).IsValid()) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }
    }

    if (auto reserved = ReserveUpdates(transforms.Size()); !reserved) {
        return reserved;
    }

    if (auto reserved = ReserveNavigationChanges(transforms.Size() * 2); !reserved) {
        return reserved;
    }

    for (usize at = 0; at < transforms.Size(); ++at) {
        const usize index = static_cast<usize>(start) + at;
        NoteNavigationChange(static_cast<int32>(index));
        perInstanceSmData_[index].transform = ToLocal(transforms[at], worldSpace);
        NoteNavigationChange(static_cast<int32>(index));
        Push(InstanceIndexUpdateType::TransformChanged, static_cast<int32>(index), -1, teleport,
             MatchedIds().IdAt(static_cast<int32>(index)));
    }

    NoteInstancesPlaced();
    OnInstanceGeometryChanged();
    SendNavigationChanges();
    Dispatch();
    return Result<void>::Success();
}

Result<void> InstancedStaticMeshComponent::BatchUpdateInstancesTransform(
    int32 start, int32 count, const Transform& transform, bool worldSpace,
    TeleportMode teleport) noexcept {
    CheckNotNotifying();
    const Transform local = ToLocal(transform, worldSpace);
    if (count <= 0 || !IsValidInstance(start) ||
        static_cast<usize>(count) > perInstanceSmData_.Size() - static_cast<usize>(start) ||
        !transform.IsValid() || !local.IsValid()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (auto reserved = ReserveUpdates(static_cast<usize>(count)); !reserved) {
        return reserved;
    }

    if (auto reserved = ReserveNavigationChanges(static_cast<usize>(count) * 2); !reserved) {
        return reserved;
    }

    for (int32 at = 0; at < count; ++at) {
        const int32 index = start + at;
        NoteNavigationChange(index);
        perInstanceSmData_[static_cast<usize>(index)].transform = local;
        NoteNavigationChange(index);
        Push(InstanceIndexUpdateType::TransformChanged, index, -1, teleport,
             MatchedIds().IdAt(index));
    }

    NoteInstancesPlaced();
    OnInstanceGeometryChanged();
    SendNavigationChanges();
    Dispatch();
    return Result<void>::Success();
}

void InstancedStaticMeshComponent::RemoveOne(int32 index) noexcept {
    const usize at = static_cast<usize>(index);
    const usize floats = static_cast<usize>(numCustomDataFloats_);
    const int32 last = GetInstanceCount() - 1;
    // UE RemoveInstanceInternal(:4006–4140): 데이터를 지운 뒤 Removed, 그 다음 옮긴 인스턴스마다
    // Relocated다. navigation에는 지운 자리와, 바꿔 지우기로 차례가 바뀐 마지막 인스턴스를 알린다.
    NoteNavigationChange(index);
    if (supportRemoveAtSwap_) {
        if (index != last) {
            NoteNavigationChange(last);
        }

        RequireReserved(perInstanceSmData_.TryRemoveAtSwap(at));
        RequireReserved(perInstanceSmCustomData_.TryRemoveAtSwap(at * floats, floats));
        if (!perInstanceRandoms_.IsEmpty()) {
            RequireReserved(perInstanceRandoms_.TryRemoveAtSwap(at));
        }

        Push(InstanceIndexUpdateType::Removed, index, -1, TeleportMode::None,
             ids_.RemoveAtSwap(index));
        if (index != last) {
            Push(InstanceIndexUpdateType::Relocated, index, last, TeleportMode::None,
                 ids_.IdAt(index));
        }
    } else {
        RequireReserved(perInstanceSmData_.TryRemoveAt(at));
        RequireReserved(perInstanceSmCustomData_.TryRemoveAt(at * floats, floats));
        if (!perInstanceRandoms_.IsEmpty()) {
            RequireReserved(perInstanceRandoms_.TryRemoveAt(at));
        }

        Push(InstanceIndexUpdateType::Removed, index, -1, TeleportMode::None, ids_.RemoveAt(index));
        for (int32 moved = index; moved < last; ++moved) {
            Push(InstanceIndexUpdateType::Relocated, moved, moved + 1, TeleportMode::None,
                 ids_.IdAt(moved));
        }
    }

    OnInstanceGeometryChanged();
    Dispatch();
}

Result<void> InstancedStaticMeshComponent::ReserveRandoms(usize total) noexcept {
    return perInstanceRandoms_.IsEmpty() ? Result<void>::Success()
                                         : perInstanceRandoms_.TryEnsureCapacity(total);
}

void InstancedStaticMeshComponent::AddRandom(usize index) noexcept {
    if (!perInstanceRandoms_.IsEmpty()) {
        RequireReserved(perInstanceRandoms_.TryPushBack(
            instanced_render::RandomAt(EffectiveRandomSeed(), static_cast<uint32>(index))));
    }
}

usize InstancedStaticMeshComponent::RemoveUpdateCount(int32 index) const noexcept {
    const usize last = perInstanceSmData_.Size() - 1;
    const usize at = static_cast<usize>(index);
    if (supportRemoveAtSwap_) {
        return at == last ? 1 : 2;
    }

    return 1 + (last - at);
}

// --- custom data ---

Result<void> InstancedStaticMeshComponent::SetNumCustomDataFloats(int32 count) noexcept {
    CheckNotNotifying();
    if (count < 0) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // UE(:3989): 같은 값이면 데이터를 그대로 둔다.
    if (count == numCustomDataFloats_) {
        return Result<void>::Success();
    }

    Array<float> fresh(perInstanceSmCustomData_.GetAllocator());
    if (auto sized = fresh.TryResize(perInstanceSmData_.Size() * static_cast<usize>(count));
        !sized) {
        return sized;
    }

    perInstanceSmCustomData_ = Move(fresh);
    numCustomDataFloats_ = count;
    renderChanges_.NoteLayout();
    OnInstanceCustomDataLayoutChanged();
    return Result<void>::Success();
}

bool InstancedStaticMeshComponent::IsValidCustomDataIndex(int32 instance,
                                                          int32 dataIndex) const noexcept {
    return IsValidInstance(instance) && dataIndex >= 0 && dataIndex < numCustomDataFloats_;
}

Result<void> InstancedStaticMeshComponent::SetCustomDataValue(int32 instance, int32 dataIndex,
                                                              float value) noexcept {
    CheckNotNotifying();
    if (!IsValidCustomDataIndex(instance, dataIndex) || !math::IsFinite(value)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const usize at = static_cast<usize>(instance) * static_cast<usize>(numCustomDataFloats_) +
                     static_cast<usize>(dataIndex);
    perInstanceSmCustomData_[at] = value;
    NoteCustomData(instance, 1);
    OnInstanceCustomDataChanged(instance, 1);
    return Result<void>::Success();
}

Result<void> InstancedStaticMeshComponent::SetCustomData(int32 instance,
                                                         Span<const float> values) noexcept {
    CheckNotNotifying();
    if (values.IsEmpty() || !IsValidInstance(instance)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // UE(:3922): 앞 min(n, NumCustomDataFloats)개만 쓴다.
    const usize floats = static_cast<usize>(numCustomDataFloats_);
    const usize written = values.Size() < floats ? values.Size() : floats;
    if (!AllFinite(values.Left(written))) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (written == 0) {
        return Result<void>::Success();
    }

    const usize base = static_cast<usize>(instance) * floats;
    for (usize at = 0; at < written; ++at) {
        perInstanceSmCustomData_[base + at] = values[at];
    }

    NoteCustomData(instance, 1);
    OnInstanceCustomDataChanged(instance, 1);
    return Result<void>::Success();
}

Result<void> InstancedStaticMeshComponent::SetCustomDataRange(int32 firstInstance,
                                                              int32 lastInstance,
                                                              Span<const float> values) noexcept {
    CheckNotNotifying();
    if (!IsValidInstance(firstInstance) || !IsValidInstance(lastInstance) ||
        firstInstance > lastInstance) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const usize floats = static_cast<usize>(numCustomDataFloats_);
    const usize instances = static_cast<usize>(lastInstance - firstInstance) + 1;
    // UE(:3951–3954): 빈 입력은 거짓이다(custom float이 없으면 늘 거부).
    if (values.IsEmpty() || values.Size() != instances * floats || !AllFinite(values)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const usize base = static_cast<usize>(firstInstance) * floats;
    for (usize at = 0; at < values.Size(); ++at) {
        perInstanceSmCustomData_[base + at] = values[at];
    }

    NoteCustomData(firstInstance, static_cast<int32>(instances));
    OnInstanceCustomDataChanged(firstInstance, static_cast<int32>(instances));
    return Result<void>::Success();
}

Result<float> InstancedStaticMeshComponent::CustomDataValue(int32 instance,
                                                            int32 dataIndex) const noexcept {
    if (!IsValidCustomDataIndex(instance, dataIndex)) {
        return Result<float>::Failure(ErrorCode::InvalidArgument);
    }

    return Result<float>::Success(
        perInstanceSmCustomData_[static_cast<usize>(instance) *
                                     static_cast<usize>(numCustomDataFloats_) +
                                 static_cast<usize>(dataIndex)]);
}

Result<Span<const float>> InstancedStaticMeshComponent::CustomData(int32 instance) const noexcept {
    if (!IsValidInstance(instance)) {
        return Result<Span<const float>>::Failure(ErrorCode::InvalidArgument);
    }

    const usize floats = static_cast<usize>(numCustomDataFloats_);
    return Result<Span<const float>>::Success(
        perInstanceSmCustomData_.View().Slice(static_cast<usize>(instance) * floats, floats));
}

// --- 그리기 설정 ---

Result<void> InstancedStaticMeshComponent::SetLodDistanceScale(float scale) noexcept {
    if (!math::IsFinite(scale)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    return AssignInstanceLodDistanceScale(scale);
}

void InstancedStaticMeshComponent::SetCullDistances(int32 start, int32 end) noexcept {
    ChangeField(&InstancedStaticMeshComponent::AssignInstanceStartCullDistance, start);
    ChangeField(&InstancedStaticMeshComponent::AssignInstanceEndCullDistance, end);
}

// --- bounds ---

ComponentBounds
InstancedStaticMeshComponent::CalcMeshBounds(const Transform& world,
                                             const ComponentBounds& mesh) const noexcept {
    if (perInstanceSmData_.IsEmpty()) {
        return MeshComponent::CalcBounds(world);
    }

    // UE CalcBoundsImpl(:3133): 메시 상자를 인스턴스 × bound 행렬로 옮겨 상자 bounds로 합치고
    // (Builder — 상자에서 구), 끝에 BoundsScale을 곱한다(CalcBounds :3057).
    ComponentBounds meshBox = mesh;
    meshBox.sphereRadius = 0.0;
    const Mat4d boundMatrix = world.ToMatrix();
    ComponentBounds result;
    if (hasPreparedBounds_ && SameBounds(preparedMeshBounds_, mesh)) {
        // 워커가 컴포넌트 공간에서 합친 상자를 옮긴다(UE HISM이 cluster tree의 상자를 옮기는 것과
        // 같다). 컴포넌트가 돌아 있으면 인스턴스마다 옮긴 것보다 조금 크다.
        result = TransformComponentBounds(preparedLocalBounds_, boundMatrix,
                                          BoundsSphereRule::BoxExtent);
    } else {
        for (usize index = 0; index < perInstanceSmData_.Size(); ++index) {
            const ComponentBounds instance = TransformComponentBounds(
                meshBox, perInstanceSmData_[index].transform.ToMatrix() * boundMatrix,
                BoundsSphereRule::BoxExtent);
            result = index == 0 ? instance : UnionBoxSphereBounds(result, instance);
        }
    }

    const double scale = static_cast<double>(BoundsScale());
    result.boxExtent = result.boxExtent * scale;
    result.sphereRadius = result.sphereRadius * scale;
    return result;
}

float InstancedStaticMeshComponent::LargestInstanceScale() const noexcept {
    if (largestInstanceScale_ < 0.0f) {
        float largest = 0.0f;
        for (const InstancedStaticMeshInstanceData& instance : perInstanceSmData_) {
            largest =
                math::Max(largest, static_cast<float>(instance.transform.scale.MaxAbsComponent()));
        }

        largestInstanceScale_ = largest;
    }

    return largestInstanceScale_;
}

#if ROCKS_WITH_EDITOR_DATA

ContentHash InstancedStaticMeshComponent::InstancesHash() const noexcept {
    if (instancesHashRevision_ != instancesRevision_) {
        PlacementHasher hasher;
        for (const InstancedStaticMeshInstanceData& instance : perInstanceSmData_) {
            hasher.Add(instance.transform);
        }

        instancesHash_ = hasher.Finish();
        instancesHashRevision_ = instancesRevision_;
    }

    return instancesHash_;
}

ContentHash InstancedStaticMeshComponent::BakedPlacementHash() const noexcept {
    if (!bakedOrigin_.component.IsNull()) {
        return bakedOrigin_.placedHash;
    }

    return keepsPlayedHash_ ? playedHash_ : InstancesHash();
}

#endif

void InstancedStaticMeshComponent::SetBakedOrigin(const BakedInstanceOrigin& origin) noexcept {
    bakedOrigin_ = origin;
    hasUnbakedInstances_ = false;
    ++bakedOriginRevision_;
}

bool InstancedStaticMeshComponent::IsInPlayWorld() const noexcept {
    const WorldKind kind = HasWorld() ? GetWorld().Kind() : WorldKind::Inactive;
    return kind == WorldKind::Game || kind == WorldKind::Tryout;
}

void InstancedStaticMeshComponent::NoteInstancesPlaced() noexcept {
    hasUnbakedInstances_ = hasUnbakedInstances_ || IsInPlayWorld();
}

void InstancedStaticMeshComponent::NoteInstancesRemoving() noexcept {
#if ROCKS_WITH_EDITOR_DATA
    // 지문을 견주는 것은 Tryout뿐이다. 자리가 따로 있으면 해시는 그쪽이 준다.
    if (!keepsPlayedHash_ && !hasUnbakedInstances_ && bakedOrigin_.component.IsNull() &&
        HasWorld() && GetWorld().Kind() == WorldKind::Tryout) {
        playedHash_ = InstancesHash();
        keepsPlayedHash_ = true;
    }
#endif
}

void InstancedStaticMeshComponent::OnTransformUpdated() noexcept {
    StaticMeshComponent::OnTransformUpdated();
    if (perInstanceSmData_.IsEmpty()) {
        // 알릴 인스턴스가 없어도 질의 기준 자세는 맞춘다. 뒤에 더하는 body는 지금 자세에 놓인다
        // (PhysicsModule 13.3절 6). 결과 반영·skipPhysicsMove 이동은 맞추지 않는다(43.10절 한계).
        if (HasSystemState(SystemStateKind::Physics) && !IsApplyingPhysicsResult()) {
            RecordBodyReferencePose();
        }

        return;
    }

    // 컴포넌트 월드 변환이 바뀌면 모든 인스턴스 월드 변환이 바뀐다(43.5절 — 부모 전파 포함).
    const InstanceIndexUpdate update{InstanceIndexUpdateType::AllTransformsChanged, -1, -1,
                                     CurrentMoveTeleport(), PrimitiveInstanceId{}};
    Deliver(Span<const InstanceIndexUpdate>(&update, 1));
}

Result<void> InstancedStaticMeshComponent::OnRegister() noexcept {
    if (auto registered = StaticMeshComponent::OnRegister(); !registered) {
        return registered;
    }

    // 저장 데이터는 setter를 거치지 않는다(staged 쓰기) — 어긋났으면 맞춘다(43.2절).
    const bool mismatch = numCustomDataFloats_ < 0 ||
                          perInstanceSmCustomData_.Size() !=
                              perInstanceSmData_.Size() * static_cast<usize>(numCustomDataFloats_);
    if (mismatch || HasInvalidInstanceTransform()) {
        ReconcileInstanceFields(true, false);
    }

    return Result<void>::Success();
}

void InstancedStaticMeshComponent::OnDestroy(EndPlayReason reason) noexcept {
    StaticMeshComponent::OnDestroy(reason);
    // UE BeginDestroy(:5553–5557): 마지막 번호로 Destroyed를 보낸다(인스턴스는 지우지 않는다).
    const InstanceIndexUpdate update{InstanceIndexUpdateType::Destroyed, GetInstanceCount() - 1, -1,
                                     TeleportMode::None, PrimitiveInstanceId{}};
    Deliver(Span<const InstanceIndexUpdate>(&update, 1));
    for (ListenerEntry& entry : listeners_) {
        entry.listener = nullptr;
    }

    listenersRemoved_ = true;
    if (notifyDepth_ == 0) {
        listeners_.Clear();
        listenersRemoved_ = false;
    }
}

// --- 필드 setter 맞추기(43.2절) ---

void InstancedStaticMeshComponent::OnInstanceDataAssigned() noexcept {
    // 편집기 원소 편집은 번호대로 맞춘다(ERD162). 번호를 모르는 길이 변경은 끝에서 맞추고, 남은
    // 인스턴스의 custom data가 어긋났을 수 있으면 Warning이다(custom data가 없거나 모두 지웠으면
    // 맞출 값이 없다).
    const bool indexed = ApplyElementEdit();
    NoteInstancesPlaced();
    ReconcileInstanceFields(!indexed && !perInstanceSmData_.IsEmpty(), false);
}

void InstancedStaticMeshComponent::OnNumCustomDataFloatsAssigned() noexcept {
    // 새 개수로 이미 맞으면(인스턴스 0개, undo·AssignDetachedValues가 custom data를 함께 되돌림)
    // 유지하고, 아니면 SetNumCustomDataFloats와 같이 0으로 다시 만든다(옛 값은 버린다 — 43.2절).
    const bool consistent =
        numCustomDataFloats_ >= 0 &&
        perInstanceSmCustomData_.Size() ==
            perInstanceSmData_.Size() * static_cast<usize>(numCustomDataFloats_);
    if (!consistent) {
        perInstanceSmCustomData_.Clear();
    }

    ReconcileInstanceFields(false, true);
}

void InstancedStaticMeshComponent::OnCustomDataAssigned() noexcept {
    ReconcileInstanceFields(true, false);
}

bool InstancedStaticMeshComponent::ApplyElementEdit() noexcept {
    const EditChangeKind kind = pendingElementKind_;
    const uint32 element = pendingElementIndex_;
    pendingElementKind_ = EditChangeKind::General;
    pendingElementIndex_ = NoEditElement;
    if (kind == EditChangeKind::General || element == NoEditElement || numCustomDataFloats_ < 0) {
        return false;
    }

    const usize floats = static_cast<usize>(numCustomDataFloats_);
    const usize count = perInstanceSmData_.Size();
    const usize actual = perInstanceSmCustomData_.Size();
    const usize at = static_cast<usize>(element);
    if (kind == EditChangeKind::ElementRemoved) {
        // UE RemoveInstanceInternal(i, true — :4076–4081): 그 묶음을 순서대로 지운다.
        if (at > count || actual != (count + 1) * floats) {
            return false;
        }

        RequireReserved(perInstanceSmCustomData_.TryRemoveAt(at * floats, floats));
        return true;
    }

    // 넣기·복제: 새 원소 자리에 0 묶음을 넣는다(UE는 끝에 붙인다 — ERD162).
    if (at >= count || actual + floats != count * floats) {
        return false;
    }

    if (!perInstanceSmCustomData_.TryResize(actual + floats)) {
        // 맞추기가 다시 확보하다 실패하면 Error 뒤 비운다(43.2절).
        return false;
    }

    for (usize from = actual; from > at * floats; --from) {
        perInstanceSmCustomData_[from - 1 + floats] = perInstanceSmCustomData_[from - 1];
    }

    for (usize offset = 0; offset < floats; ++offset) {
        perInstanceSmCustomData_[at * floats + offset] = 0.0f;
    }

    return true;
}

bool InstancedStaticMeshComponent::HasInvalidInstanceTransform() const noexcept {
    for (const InstancedStaticMeshInstanceData& instance : perInstanceSmData_) {
        if (!instance.transform.IsValid()) {
            return true;
        }
    }

    return false;
}

void InstancedStaticMeshComponent::ReconcileInstanceFields(bool warnOnMismatch,
                                                           bool layoutChanged) noexcept {
    CheckNotNotifying();
    if (numCustomDataFloats_ < 0) {
        Log::Warning(
            LogInstancedStaticMesh,
            "Instanced static mesh #{Slot} had {Count} custom floats per instance; using 0 "
            "({Code})",
            Handle().slot, numCustomDataFloats_, DiagInstancedStaticMeshCustomDataSize);
        numCustomDataFloats_ = 0;
    }

    const usize expected = perInstanceSmData_.Size() * static_cast<usize>(numCustomDataFloats_);
    const usize actual = perInstanceSmCustomData_.Size();
    if (actual != expected) {
        if (warnOnMismatch) {
            Log::Warning(LogInstancedStaticMesh,
                         "Instanced static mesh #{Slot} has {Actual} custom data values but needs "
                         "{Expected}; padding with zeros or truncating ({Code})",
                         Handle().slot, actual, expected, DiagInstancedStaticMeshCustomDataSize);
        }

        if (auto sized = perInstanceSmCustomData_.TryResize(expected); !sized) {
            // 불변식이 깨진 채 두지 않는다(43.2절).
            Log::Error(LogInstancedStaticMesh,
                       "Instanced static mesh #{Slot} could not fit its custom data ({Error}); "
                       "removing all instances",
                       Handle().slot, ErrorCodeName(sized.Error()));
            perInstanceSmData_.Clear();
            perInstanceSmCustomData_.Clear();
        }
    }

    // 저장·경로 쓰기는 API 검증을 거치지 않는다 — 렌더·질의·물리에 NaN을 넣지 않는다(ERD163).
    usize invalid = 0;
    usize first = 0;
    for (usize at = 0; at < perInstanceSmData_.Size(); ++at) {
        if (!perInstanceSmData_[at].transform.IsValid()) {
            if (invalid == 0) {
                first = at;
            }

            perInstanceSmData_[at].transform = Transform::Identity();
            ++invalid;
        }
    }

    if (invalid > 0) {
        Log::Warning(LogInstancedStaticMesh,
                     "Instanced static mesh #{Slot} had {Count} invalid instance transforms "
                     "(first {First}); using identity ({Code})",
                     Handle().slot, invalid, first, DiagInstancedStaticMeshInstanceTransform);
    }

    // 어느 인스턴스가 어디로 갔는지 모르므로 앞의 id는 모두 무효이고, 준 random은 버린다(43.11절,
    // 43.12절).
    perInstanceRandoms_.Clear();
    ids_.Reset(GetInstanceCount());
    OnInstanceGeometryChanged();
    NotifyRebuilt(layoutChanged, SharedPtr<const render::RenderInstancePayload>(), 0);
}

void InstancedStaticMeshComponent::NotifyRebuilt(
    bool layoutChanged, const SharedPtr<const render::RenderInstancePayload>& prepared,
    int32 preparedSeed) noexcept {
    renderChanges_.NoteRebuilt(ids_.SlotCount());
    renderChanges_.SetPrepared(prepared, preparedSeed);
    if (layoutChanged) {
        OnInstanceCustomDataLayoutChanged();
    }

    RebuildInstanceBodies();
    OnInstancesRebuilt();
    NotifyNavigationDataChanged();
    const InstanceIndexUpdate update{InstanceIndexUpdateType::Reset, GetInstanceCount() - 1, -1,
                                     TeleportMode::None, PrimitiveInstanceId{}};
    Deliver(Span<const InstanceIndexUpdate>(&update, 1));
}

// --- 알림(43.5절) ---

Result<InstanceIndexListenerHandle>
InstancedStaticMeshComponent::AddInstanceIndexListener(InstanceIndexListener& listener) noexcept {
    const uint32 id = nextListenerId_;
    if (auto pushed = listeners_.TryPushBack(ListenerEntry{&listener, id}); !pushed) {
        return Result<InstanceIndexListenerHandle>::Failure(pushed.Error());
    }

    ++nextListenerId_;
    return Result<InstanceIndexListenerHandle>::Success(InstanceIndexListenerHandle{id});
}

Result<void> InstancedStaticMeshComponent::RemoveInstanceIndexListener(
    InstanceIndexListenerHandle handle) noexcept {
    for (usize at = 0; at < listeners_.Size(); ++at) {
        ListenerEntry& entry = listeners_[at];
        if (entry.id != handle.id || entry.listener == nullptr || handle.IsNull()) {
            continue;
        }

        if (notifyDepth_ > 0) {
            // 같은 알림의 남은 차례에서 부르지 않는다. 목록 정리는 알림이 끝난 뒤다.
            entry.listener = nullptr;
            listenersRemoved_ = true;
        } else {
            RequireReserved(listeners_.TryRemoveAt(at));
        }

        return Result<void>::Success();
    }

    return Result<void>::Failure(ErrorCode::InvalidArgument);
}

void InstancedStaticMeshComponent::CheckNotNotifying() const noexcept {
    if (notifyDepth_ > 0) {
        Log::Fatal(LogInstancedStaticMesh,
                   "InstancedStaticMeshComponent instances changed during an index update "
                   "notification");
    }
}

Result<void> InstancedStaticMeshComponent::ReserveUpdates(usize updates) noexcept {
    return updates_.TryEnsureCapacity(updates);
}

void InstancedStaticMeshComponent::Push(InstanceIndexUpdateType type, int32 index, int32 oldIndex,
                                        TeleportMode teleport,
                                        PrimitiveInstanceId instanceId) noexcept {
    RequireReserved(
        updates_.TryPushBack(InstanceIndexUpdate{type, index, oldIndex, teleport, instanceId}));
}

void InstancedStaticMeshComponent::Dispatch() noexcept {
    Deliver(updates_.View());
    updates_.Clear();
}

void InstancedStaticMeshComponent::Deliver(Span<const InstanceIndexUpdate> updates) noexcept {
    ++notifyDepth_;
    // body와 렌더러에 보낼 변경이 먼저(UE UpdateInstanceBodyTransform·
    // FInstancedMeshComponentBodies — ERD164), 그다음 내부 hook, 구독자 차례다(UE도 body 갱신 뒤
    // delegate — 43.5절).
    SyncInstanceBodies(updates);
    SyncRenderChanges(updates);
    SyncRenderState(updates);
    OnInstancesChanged(updates);
    // 알림 중 추가된 구독자는 다음 알림부터다(지금 수까지만 부른다). 목록이 바뀌어도 번호로 다시
    // 읽는다(추가가 저장소를 옮길 수 있다).
    const usize count = listeners_.Size();
    for (usize at = 0; at < count && at < listeners_.Size(); ++at) {
        InstanceIndexListener* listener = listeners_[at].listener;
        if (listener != nullptr) {
            listener->OnInstanceIndicesUpdated(*this, updates);
        }
    }

    --notifyDepth_;
    if (notifyDepth_ == 0 && listenersRemoved_) {
        usize kept = 0;
        for (usize at = 0; at < listeners_.Size(); ++at) {
            if (listeners_[at].listener != nullptr) {
                listeners_[kept] = listeners_[at];
                ++kept;
            }
        }

        RequireReserved(listeners_.TryResize(kept));
        listenersRemoved_ = false;
    }
}

// --- 변환 ---

Transform3d InstancedStaticMeshComponent::ComponentToWorld() const noexcept {
    // UE GetComponentTransform(): 회전·위치·scale 성분(shear 없음 — 25.5절 WorldQuaternion·
    // 24.3.6절 WorldScale3D).
    return Transform3d(WorldQuaternion(), WorldLocation(), WorldScale3D());
}

Transform InstancedStaticMeshComponent::ToLocal(const Transform& transform,
                                                bool worldSpace) const noexcept {
    if (!worldSpace) {
        return transform;
    }

    // UE GetRelativeTransform(GetComponentTransform()).
    return transform.ToTransform3d().RelativeToDiscardShear(ComponentToWorld()).ToTransform();
}

void InstancedStaticMeshComponent::OnInstanceGeometryChanged() noexcept {
    // UE InvalidateCachedBounds·MarkRenderStateDirty — 렌더러에는 바뀐 자리만 간다(43.12절).
    hasPreparedBounds_ = false;
    largestInstanceScale_ = -1.0f;
    ++instancesRevision_;
    InvalidateBounds();
}

} // namespace rocks
