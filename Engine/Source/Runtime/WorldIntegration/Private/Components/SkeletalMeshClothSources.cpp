#include <Cloth/ClothCollisionSource.h>
#include <Core/Diagnostics/Log.h>
#include <World/Component.generated.h>
#include <World/ComponentValueChecks.h>
#include <World/Primitives/PrimitiveComponent.generated.h>
#include <World/SceneComponent.generated.h>
#include <World/World.h>
#include <WorldIntegration/Components/AnimationMode.generated.h>
#include <WorldIntegration/Components/KinematicBonesUpdateToPhysics.generated.h>
#include <WorldIntegration/Components/MeshComponent.generated.h>
#include <WorldIntegration/Components/PhysicsTransformUpdateMode.generated.h>
#include <WorldIntegration/Components/SkeletalMeshComponent.generated.h>
#include <WorldIntegration/Components/SkeletalMeshComponent.h>
#include <WorldIntegration/Components/SkinCacheUsage.generated.h>
#include <WorldIntegration/Components/SkinnedMeshComponent.generated.h>
#include <WorldIntegration/Components/SkinnedMeshShared.h>
#include <WorldIntegration/Components/VisibilityBasedPoseTick.generated.h>
#include <WorldIntegration/Physics/PhysicsAssetShared.h>

#include "SkeletalMeshClothInstance.h"
#include "SkeletalMeshClothSources.h"

// 천 충돌 원천과 외부 충돌 다시 모으기다(Docs/Design/ClothSimulation 13.4절 — UE
// SkeletalMeshComponentPhysics.cpp:3286–3299, 3320–3417, 3461–3505).
namespace rocks {

namespace {

constexpr LogCategory LogSkeletalMeshClothSources{"WorldIntegration.SkeletalMeshCloth"};

// 컴포넌트 → 월드다(천 문맥 componentToWorld와 같은 식 — 13.3.6절).
Transform ClothSourceComponentToWorld(const SceneComponent& component) noexcept {
    return Transform(component.WorldQuaternion(), component.WorldLocation(),
                     component.WorldScale3D());
}

// 외부 목록을 비운다(용량은 둔다 — UE ClearExternalCollisions, 3.11절).
void ClearClothExternalCollisions(ClothCollisionData& external) noexcept {
    external.spheres.Clear();
    external.connections.Clear();
    external.boxes.Clear();
    external.convexes.Clear();
    external.usedBones.Clear();
    external.rootBoneScale = 1.0;
}

// 원천 항목 캐시를 mesh 뼈에 묶는다(13.4.4절 — 메시가 바뀔 때만). 오류: 할당 실패.
Result<void> BindClothSourceEntry(SkeletalMeshClothSources::Entry& entry,
                                  const SkinnedMeshShared& mesh, Allocator& allocator) noexcept {
    const PoseSkeleton& bones = mesh.bones;
    Array<Name> names(allocator);
    if (auto reserved = names.TryReserve(bones.BoneCount()); !reserved) {
        return reserved;
    }

    for (uint32 bone = 0; bone < bones.BoneCount(); ++bone) {
        (void)names.TryPushBack(bones.BoneName(bone));
    }

    return BindClothCollisionSource(entry.physicsAsset->clothCollisionSource, names.View(),
                                    entry.shapes);
}

} // namespace

// --- 표지(13.4.1절) ---

void SkeletalMeshComponent::UpdateClothTransform(TeleportMode teleport) noexcept {
    // 진행 중 작업이 있어도 표지만 세운다. 모으기는 다음 문맥 갱신(합류 뒤)이다.
    pendingClothTransformUpdate_ = true;
    if (teleport > pendingClothTeleport_) {
        pendingClothTeleport_ = teleport;
    }
}

bool SkeletalMeshComponent::TakeClothCollisionSourceNotices() noexcept {
    if (!clothSources_) {
        return false;
    }

    bool notified = false;
    for (SkeletalMeshClothSources::Entry& entry : clothSources_->entries) {
        if (entry.notice->notified) {
            entry.notice->notified = false;
            notified = true;
        }
    }

    return notified;
}

// --- 모으기(13.4.5절) ---

void SkeletalMeshComponent::UpdateClothTransformImp() noexcept {
    if (!clothInstance_) {
        return;
    }

    ClearClothExternalCollisions(clothInstance_->ExternalCollisions());
    if (clothSources_ && HasWorld()) {
        // 등록 차례로 덧붙인다(UE CopyClothCollisionSources). 풀 수 없는 원천은 건너뛴다.
        World& world = GetWorld();
        for (usize index = 0; index < clothSources_->entries.Size(); ++index) {
            const ObjectHandle source = clothSources_->entries[index].component;
            if (source == Handle()) {
                CopyClothCollisionSource(index, *this);
                continue;
            }

            (void)world.With<SkeletalMeshComponent>(source,
                                                    [&](SkeletalMeshComponent& component) noexcept {
                                                        CopyClothCollisionSource(index, component);
                                                    });
        }
    }

    // 환경이다(UE ProcessClothCollisionWithEnvironment — 13.4.7절).
    AppendClothEnvironmentCollisions();
}

void SkeletalMeshComponent::CopyClothCollisionSource(usize entry,
                                                     const SkeletalMeshComponent& source) noexcept {
    SkeletalMeshClothSources::Entry& item = clothSources_->entries[entry];
    // UE GetSkeletalMeshAsset() null이면 건너뛴다.
    const SharedPtr<const SkinnedMeshShared>& mesh = source.LoadedSkinnedMeshShared();
    if (!mesh) {
        return;
    }

    // 처음이거나 원천 메시가 바뀌었으면 다시 묶는다(UE !bCached || CachedSkeletalMesh != 메시).
    if (!item.cached || item.cachedMesh.Lock().Get() != mesh.Get()) {
        item.cached = false;
        if (auto bound = BindClothSourceEntry(item, *mesh, clothData_.GetAllocator()); !bound) {
            Log::Warning(LogSkeletalMeshClothSources,
                         "Skeletal mesh component #{Slot} could not cache cloth collision source "
                         "#{Source}: {Error}",
                         Handle().slot, item.component.slot, ErrorCodeName(bound.Error()));
            return;
        }

        item.cachedMesh = WeakPtr<const SkinnedMeshShared>(mesh);
        item.cached = true;
    }

    // 같은 컴포넌트는 항등 K다(UE ComponentToComponentTransform 기본값).
    const Transform toCloth = source.Handle() == Handle()
                                  ? Transform()
                                  : ClothCollisionSourceToCloth(ClothSourceComponentToWorld(source),
                                                                ClothSourceComponentToWorld(*this));
    if (auto added =
            rocks::AppendClothCollisionSource(item.shapes, source.ComponentSpaceTransforms(),
                                              toCloth, clothInstance_->ExternalCollisions());
        !added) {
        Log::Warning(LogSkeletalMeshClothSources,
                     "Skeletal mesh component #{Slot} could not add cloth collision source "
                     "#{Source}: {Error}",
                     Handle().slot, item.component.slot, ErrorCodeName(added.Error()));
    }
}

// --- 원천 API(13.4.3절) ---

Result<void> SkeletalMeshComponent::AddClothCollisionSource(
    ObjectHandle source, SharedPtr<const PhysicsAssetShared> physicsAsset) noexcept {
    if (!HasWorld() || source.IsNull() || !physicsAsset) {
        return component_checks::Invalid();
    }

    // 같은 쌍이면 아무것도 하지 않는다(UE FindByPredicate).
    if (clothSources_) {
        for (const SkeletalMeshClothSources::Entry& entry : clothSources_->entries) {
            if (entry.component == source && entry.physicsAsset.Get() == physicsAsset.Get()) {
                return Result<void>::Success();
            }
        }
    }

    World& world = GetWorld();
    const bool self = source == Handle();
    if (!self &&
        !world.With<SkeletalMeshComponent>(source, [](SkeletalMeshComponent&) noexcept {})) {
        return component_checks::Invalid();
    }

    Allocator& allocator = clothData_.GetAllocator();
    if (!clothSources_) {
        auto made = UniquePtr<SkeletalMeshClothSources>::TryMake(allocator, allocator);
        if (!made) {
            return Result<void>::Failure(made.Error());
        }

        clothSources_ = Move(made.Value());
    }

    auto notice = SharedPtr<SkeletalMeshClothSources::Notice>::TryMake(allocator);
    if (!notice) {
        return Result<void>::Failure(notice.Error());
    }

    if (auto reserved = clothSources_->entries.TryReserve(clothSources_->entries.Size() + 1);
        !reserved) {
        return reserved;
    }

    // 원천 알림은 항목 칸의 약한 lambda만 든다(CXD40).
    SkeletalMeshClothSources::Notice* cell = notice.Value().Get();
    auto subscribe = [&](SkeletalMeshComponent& component) noexcept {
        return component.RegisterOnBoneTransformsFinalized(Delegate<void()>::CreateWeakLambda(
            notice.Value(), [cell]() noexcept { cell->notified = true; }));
    };
    Result<DelegateHandle> subscribed =
        self ? subscribe(*this) : world.With<SkeletalMeshComponent>(source, subscribe);
    if (!subscribed) {
        return Result<void>::Failure(subscribed.Error());
    }

    SkeletalMeshClothSources::Entry entry(allocator);
    entry.component = source;
    entry.physicsAsset = Move(physicsAsset);
    entry.notice = Move(notice.Value());
    entry.finalizedHandle = subscribed.Value();
    // 용량을 앞에서 잡았으므로 실패하지 않는다.
    (void)clothSources_->entries.TryPushBack(Move(entry));
    // 천 시작 항목이 원천 pose 뒤에 돈다(UE ClothTickFunction.AddPrerequisite). 자기 자신은 0번 →
    // 주 Tick 기본 선행이 있어 걸지 않는다(CXD41). Framework 출처라 사용자 간선과 섞이지 않고,
    // 순환이면 World가 Warning 뒤 걸지 않는다.
    if (!self) {
        if (auto ordered = world.AddTickPrerequisite(
                TickPoint{Handle(), TickFunctionHook(ClothStartTickFunction)},
                TickPoint{source, TickHook::Update}, TickEdgeSource::Framework);
            !ordered) {
            Log::Warning(
                LogSkeletalMeshClothSources,
                "Skeletal mesh component #{Slot} could not order its cloth after collision "
                "source #{Source}: {Error}",
                Handle().slot, source.slot, ErrorCodeName(ordered.Error()));
        }
    }

    return Result<void>::Success();
}

void SkeletalMeshComponent::RemoveClothCollisionSources(ObjectHandle source) noexcept {
    if (source.IsNull() || !clothSources_) {
        return;
    }

    bool removed = false;
    bool removedSource = false;
    // 뒤에서부터 지워 앞 번호가 그대로다(남은 항목 차례는 지킨다).
    for (usize index = clothSources_->entries.Size(); index > 0; --index) {
        const ObjectHandle component = clothSources_->entries[index - 1].component;
        const bool matches = component == source;
        if (matches || !IsClothCollisionSourceAlive(component)) {
            removedSource = removedSource || matches;
            EraseClothCollisionSource(index - 1);
            removed = true;
        }
    }

    // 우리가 건 간선만 뗀다(UE는 사라진 항목만 지워도 뗀다 — CXD41).
    if (removedSource && source != Handle()) {
        RemoveClothCollisionSourcePrerequisite(source);
    }

    if (removed) {
        UpdateClothTransform(TeleportMode::None);
    }
}

void SkeletalMeshComponent::RemoveClothCollisionSource(
    ObjectHandle source, const SharedPtr<const PhysicsAssetShared>& physicsAsset) noexcept {
    if (source.IsNull() || !physicsAsset || !clothSources_) {
        return;
    }

    bool removed = false;
    bool removedSource = false;
    for (usize index = clothSources_->entries.Size(); index > 0; --index) {
        const SkeletalMeshClothSources::Entry& entry = clothSources_->entries[index - 1];
        const bool matches =
            entry.component == source && entry.physicsAsset.Get() == physicsAsset.Get();
        if (matches || !IsClothCollisionSourceAlive(entry.component)) {
            removedSource = removedSource || matches;
            EraseClothCollisionSource(index - 1);
            removed = true;
        }
    }

    if (!removed) {
        return;
    }

    // source를 쓰는 항목이 남지 않을 때만 뗀다(UE bRemovePrerequisite).
    bool stillUsed = false;
    for (const SkeletalMeshClothSources::Entry& entry : clothSources_->entries) {
        stillUsed = stillUsed || entry.component == source;
    }

    if (removedSource && !stillUsed && source != Handle()) {
        RemoveClothCollisionSourcePrerequisite(source);
    }

    UpdateClothTransform(TeleportMode::None);
}

void SkeletalMeshComponent::ResetClothCollisionSources() noexcept {
    if (!clothSources_ || clothSources_->entries.IsEmpty()) {
        return;
    }

    // 살아 있는 원천의 선행을 뗀다(같은 원천 둘째 항목은 NotFound라 무시된다).
    for (usize index = clothSources_->entries.Size(); index > 0; --index) {
        const ObjectHandle component = clothSources_->entries[index - 1].component;
        if (component != Handle() && IsClothCollisionSourceAlive(component)) {
            RemoveClothCollisionSourcePrerequisite(component);
        }

        EraseClothCollisionSource(index - 1);
    }

    UpdateClothTransform(TeleportMode::None);
}

usize SkeletalMeshComponent::ClothCollisionSourceCount() const noexcept {
    return clothSources_ ? clothSources_->entries.Size() : 0;
}

const ClothCollisionData* SkeletalMeshComponent::GetClothExternalCollisions() const noexcept {
    return clothInstance_ ? &clothInstance_->ExternalCollisions() : nullptr;
}

void SkeletalMeshComponent::EraseClothCollisionSource(usize entry) noexcept {
    const SkeletalMeshClothSources::Entry& item = clothSources_->entries[entry];
    const DelegateHandle handle = item.finalizedHandle;
    // 원천이 살아 있으면 구독을 뗀다(UE 소멸자). 풀 수 없으면 칸만 버린다 — 원천 delegate는
    // 부르지 않고 정리된다(CXD40).
    if (item.component == Handle()) {
        (void)UnregisterOnBoneTransformsFinalized(handle);
    } else if (HasWorld()) {
        (void)GetWorld().With<SkeletalMeshComponent>(
            item.component, [handle](SkeletalMeshComponent& component) noexcept {
                (void)component.UnregisterOnBoneTransformsFinalized(handle);
            });
    }

    (void)clothSources_->entries.TryRemoveAt(entry);
}

bool SkeletalMeshComponent::IsClothCollisionSourceAlive(ObjectHandle source) noexcept {
    if (source == Handle()) {
        return true;
    }

    // World 밖이면 판정할 수 없어 살아 있는 것으로 둔다(같은 쌍만 지운다).
    if (!HasWorld()) {
        return true;
    }

    return static_cast<bool>(
        GetWorld().With<SkeletalMeshComponent>(source, [](SkeletalMeshComponent&) noexcept {}));
}

void SkeletalMeshComponent::RemoveClothCollisionSourcePrerequisite(ObjectHandle source) noexcept {
    if (!HasWorld()) {
        return;
    }

    (void)GetWorld().RemoveTickPrerequisite(
        TickPoint{Handle(), TickFunctionHook(ClothStartTickFunction)},
        TickPoint{source, TickHook::Update}, TickEdgeSource::Framework);
}

// --- pose 확정 알림(13.4.2절) ---

Result<DelegateHandle>
SkeletalMeshComponent::RegisterOnBoneTransformsFinalized(Delegate<void()>&& delegate) noexcept {
    return boneTransformsFinalized_.TryAdd(Move(delegate));
}

bool SkeletalMeshComponent::UnregisterOnBoneTransformsFinalized(DelegateHandle handle) noexcept {
    return boneTransformsFinalized_.Remove(handle);
}

void SkeletalMeshComponent::BroadcastBoneTransformsFinalized() noexcept {
    boneTransformsFinalized_.Broadcast();
}

} // namespace rocks
