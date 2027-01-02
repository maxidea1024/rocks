#include "AnimationPreviewFollower.h"

#include <Core/Containers/Span.h>
#include <Core/Error.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <Object/SoftObjectRef.h>
#include <World/World.h>
#include <WorldIntegration/Components/SkeletalMeshComponent.generated.h>
#include <WorldIntegration/Components/SkeletalMeshComponent.h>
#include <WorldIntegration/Components/SkinnedMeshShared.h>
#include <WorldIntegration/Components/VisibilityBasedPoseTick.h>

namespace rocks::editor {

Result<void> AnimationPreviewFollower::Start(World& world) noexcept {
    if (auto placed = mesh_.Show(world, EditorPreviewMeshKind::Skeletal, AssetId{}); !placed) {
        return placed;
    }

    world_ = &world;
    shown_ = {};
    return world.With<SkeletalMeshComponent>(
        mesh_.Component(), [](SkeletalMeshComponent& mesh) noexcept {
            // 렌더러가 메시를 보았는지와 상관없이 자세를 보낸다.
            mesh.SetVisibilityBasedPoseTick(VisibilityBasedPoseTick::AlwaysTickPoseAndRefreshBones);
            mesh.SetVisibility(false);
        });
}

void AnimationPreviewFollower::Stop() noexcept {
    taken_ = {};
    pose_.Clear();
    morphs_.Clear();
    if (world_ == nullptr) {
        return;
    }

    (void)world_->With<SkeletalMeshComponent>(mesh_.Component(),
                                              [](SkeletalMeshComponent& mesh) noexcept {
                                                  mesh.SetVisibility(false);
                                                  mesh.DebugStopShowingPose();
                                              });
    // 감췄으므로 메시를 놓지 못해도 화면은 같다. 그때는 다음 Start가 바꾼다.
    (void)mesh_.Show(*world_, EditorPreviewMeshKind::Skeletal, AssetId{});
    shown_ = {};
}

void AnimationPreviewFollower::Forget() noexcept {
    world_ = nullptr;
    mesh_.Forget();
    taken_ = {};
    shown_ = {};
    pose_.Clear();
    morphs_.Clear();
}

Result<void> AnimationPreviewFollower::Take(const SkeletalMeshComponent& from) noexcept {
    if (from.LoadedSkinnedMesh() == nullptr) {
        taken_ = {};
        return Result<void>::Success();
    }

    Result<void> taken = Take(from, from.ComponentSpaceTransforms());
    if (taken) {
        hasAllBones_ = false;
    }

    return taken;
}

Result<void> AnimationPreviewFollower::Take(const SkeletalMeshComponent& from,
                                            Span<const Transform3f> pose) noexcept {
    const Span<const float> morphs = from.MorphWeights();
    // 자리를 먼저 마련하면 아래의 복사는 실패하지 않는다.
    Result<void> reserved = pose_.TryReserve(pose.Size());
    reserved = reserved ? morphs_.TryReserve(morphs.Size()) : Move(reserved);
    if (!reserved) {
        return reserved;
    }

    pose_.Clear();
    morphs_.Clear();
    (void)pose_.TryAppend(pose);
    (void)morphs_.TryAppend(morphs);
    taken_ = from.GetSkinnedAsset().asset;
    lod_ = from.RenderLod();
    hasAllBones_ = true;
    return Result<void>::Success();
}

Result<void> AnimationPreviewFollower::Place(const Transform& place, bool isContinuous) noexcept {
    if (world_ == nullptr) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    return world_->With<SkeletalMeshComponent>(
        mesh_.Component(), [&place, isContinuous](SkeletalMeshComponent& mesh) noexcept {
            if (!isContinuous) {
                mesh.ResetSceneVelocity();
            }

            return mesh.SetWorldLocationAndRotation(place.translation, place.rotation);
        });
}

Result<void> AnimationPreviewFollower::Show(const Optional<int32>& lod) noexcept {
    if (world_ == nullptr) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    if (!(shown_ == taken_)) {
        // 새 메시의 자세를 넣을 때까지 감춘다.
        const Result<void> hidden = world_->With<SkeletalMeshComponent>(
            mesh_.Component(),
            [](SkeletalMeshComponent& mesh) noexcept { mesh.SetVisibility(false); });
        if (!hidden) {
            return Result<void>::Failure(hidden.Error());
        }

        if (auto changed = mesh_.Show(*world_, EditorPreviewMeshKind::Skeletal, taken_); !changed) {
            return changed;
        }

        shown_ = taken_;
    }

    return world_->With<SkeletalMeshComponent>(
        mesh_.Component(),
        [this, &lod](SkeletalMeshComponent& mesh) noexcept { return ShowPose(mesh, lod); });
}

Result<void> AnimationPreviewFollower::ShowPose(SkeletalMeshComponent& mesh,
                                                const Optional<int32>& lod) noexcept {
    // 받은 자세에는 lod_가 쓰는 본만 맞게 들어 있다. 더 자세한 LOD를 그리면 나머지 본에 붙은 곳이
    // 늘어난다.
    // 0은 자동, n + 1은 LOD n이다.
    int32 forcedLod = lod ? math::Max(*lod, lod_) + 1 : lod_ + 1;
    if (hasAllBones_) {
        forcedLod = lod ? *lod + 1 : 0;
    }

    if (auto forced = mesh.SetForcedLodModel(forcedLod); !forced) {
        return forced;
    }

    if (!taken_.IsNull()) {
        const Result<void> posed = mesh.DebugShowPose(taken_, lod_, pose_.View(), morphs_.View());
        if (posed) {
            mesh.SetVisibility(true);
        } else if (posed.Error() != ErrorCode::NotReady) {
            return Result<void>::Failure(posed.Error());
        }
    }

    // 자세를 화면에 보낸다.
    return mesh.AdvanceInEditor(0.0);
}

} // namespace rocks::editor
