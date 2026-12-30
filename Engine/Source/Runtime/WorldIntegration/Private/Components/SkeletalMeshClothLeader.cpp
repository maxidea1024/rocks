#include <World/Component.generated.h>
#include <World/Primitives/PrimitiveComponent.generated.h>
#include <World/SceneComponent.generated.h>
#include <World/World.h>
#include <WorldIntegration/Components/AnimationMode.generated.h>
#include <WorldIntegration/Components/ClothSimulationUpdate.h>
#include <WorldIntegration/Components/KinematicBonesUpdateToPhysics.generated.h>
#include <WorldIntegration/Components/MeshComponent.generated.h>
#include <WorldIntegration/Components/PhysicsTransformUpdateMode.generated.h>
#include <WorldIntegration/Components/SkeletalMeshComponent.generated.h>
#include <WorldIntegration/Components/SkeletalMeshComponent.h>
#include <WorldIntegration/Components/SkinCacheUsage.generated.h>
#include <WorldIntegration/Components/SkinnedMeshComponent.generated.h>
#include <WorldIntegration/Components/VisibilityBasedPoseTick.generated.h>

#include "SkeletalMeshClothInstance.h"

// SkeletalMeshComponent leader pose 천과 렌더 값이다(Docs/Design/ClothSimulation 13.5절 — CX7d):
// 묶기·풀기와 GetUpdateClothSimulationData. leader가 있을 때의 문맥·되돌림·합류는
// SkeletalMeshCloth.cpp다.
namespace rocks {

namespace {

// source 결과를 target 끝에 값으로 복사한다(UE 맵 복사). 오류: 할당 실패.
Result<void> CopyClothLeaderResults(Span<const ClothSimResult> source,
                                    Array<ClothSimResult>& target) noexcept {
    Allocator& allocator = target.GetAllocator();
    if (!target.TryReserve(source.Size())) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    for (const ClothSimResult& from : source) {
        auto added = target.TryEmplaceBack(allocator);
        if (!added) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        ClothSimResult& to = *added.Value();
        if (!to.positions.TryAppend(from.positions.View()) ||
            !to.normals.TryAppend(from.normals.View())) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        to.transform = from.transform;
        to.componentRelativeTransform = from.componentRelativeTransform;
        to.lod = from.lod;
    }

    return Result<void>::Success();
}

// 내보낼 결과가 하나라도 있는지다(UE는 결과 없는 천을 맵에서 뺀다 — SMC:2795–2803).
bool HasClothLeaderResult(Span<const ClothSimResult> results) noexcept {
    for (const ClothSimResult& result : results) {
        if (!result.positions.IsEmpty()) {
            return true;
        }
    }

    return false;
}

} // namespace

void SkeletalMeshComponent::BindClothToLeaderPoseComponent() noexcept {
    // UE SMC:5059–5077 차례다(13.5.1절). leader가 SkeletalMeshComponent가 아니면 빌리지 못한다.
    if (!HasWorld()) {
        return;
    }

    auto bindable = GetWorld().With<SkeletalMeshComponent>(
        LeaderPoseComponent(), [this](SkeletalMeshComponent& leader) noexcept {
            return leader.GetSkinnedAsset() == GetSkinnedAsset() &&
                   leader.clothInstance_.Get() != nullptr && clothInstance_.Get() != nullptr;
        });
    if (!bindable || !bindable.Value()) {
        return;
    }

    SetDisableClothSimulation(true);
    bindClothToLeader_ = true;
}

void SkeletalMeshComponent::UnbindClothFromLeaderPoseComponent(
    bool restoreSimulationSpace) noexcept {
    // UE 5.8 본문도 읽지 않는 인자다(SMC:5079–5091 — 13.5.1절).
    (void)restoreSimulationSpace;
    if (!bindClothToLeader_ || !HasWorld()) {
        return;
    }

    auto leaderAlive = GetWorld().With<SkeletalMeshComponent>(
        LeaderPoseComponent(), [](SkeletalMeshComponent&) noexcept {});
    if (!leaderAlive) {
        return;
    }

    if (clothInstance_) {
        SetDisableClothSimulation(false);
    }

    bindClothToLeader_ = false;
}

Result<void>
SkeletalMeshComponent::GetUpdateClothSimulationData(ClothSimulationUpdate& out) noexcept {
    // UE SMCP:3849–3875 차례다(13.5.4절). 결과는 천 인스턴스가 있을 때만 준다(UE
    // GetCurrentClothingData_AnyThread). 천을 지웠거나 천 없는 메시로 바꾼 뒤의 옛 결과를 새 메시에
    // 그리지 않는다.
    const auto resultsOf = [](const SkeletalMeshComponent& component) noexcept {
        return component.clothInstance_ ? Span<const ClothSimResult>(component.clothData_.View())
                                        : Span<const ClothSimResult>{};
    };
    out.results.Clear();
    out.blendWeight = 0.0f;
    out.revision = 0;
    out.teleported = false;
    out.source = ObjectHandle{};
    out.componentToWorld = Transform(WorldQuaternion(), WorldLocation(), WorldScale3D());
    // 묶인 follower는 leader 결과다(2). leader가 SkeletalMeshComponent가 아니면(없음 포함) 빌리지
    // 못해 3·4로 간다 — 묶여 있으니 4다. revision·teleported는 결과 출처의 값이다(14.3절).
    bool copiedFromLeader = false;
    bool copied = true;
    uint64 revision = clothResultRevision_;
    bool teleported = clothResultTeleported_;
    ObjectHandle source = Handle();
    if (bindClothToLeader_ && HasWorld()) {
        auto leaderCopy = GetWorld().With<SkeletalMeshComponent>(
            LeaderPoseComponent(), [&out, &revision, &teleported, &source,
                                    &resultsOf](SkeletalMeshComponent& leader) noexcept {
                revision = leader.clothResultRevision_;
                teleported = leader.clothResultTeleported_;
                source = leader.Handle();
                return static_cast<bool>(CopyClothLeaderResults(resultsOf(leader), out.results));
            });
        if (leaderCopy) {
            copiedFromLeader = true;
            copied = leaderCopy.Value();
        }
    }

    if (!copiedFromLeader) {
        if (disableClothSimulation_ || bindClothToLeader_) {
            return Result<void>::Success();
        }

        copied = static_cast<bool>(CopyClothLeaderResults(resultsOf(*this), out.results));
    }

    if (!copied) {
        out.results.Clear();
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    if (!HasClothLeaderResult(out.results.View())) {
        out.results.Clear();
        return Result<void>::Success();
    }

    out.blendWeight = clothBlendWeight_;
    out.revision = revision;
    out.teleported = teleported;
    out.source = source;
    return Result<void>::Success();
}

} // namespace rocks
