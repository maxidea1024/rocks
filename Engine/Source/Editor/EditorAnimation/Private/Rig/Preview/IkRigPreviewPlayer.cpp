#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "IkRigPreviewPlayer.h"

#include <Animation/AnimationClip.generated.h>
#include <Animation/AnimationClip.h>
#include <Animation/Composition/AnimationComposition.generated.h>
#include <Animation/Composition/AnimationComposition.h>
#include <AnimationRuntime/Composition/AnimationCompositionData.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <Object/SoftObjectRef.h>
#include <WorldIntegration/Components/AnimationBlendShared.h>
#include <WorldIntegration/Components/AnimationClipShared.h>
#include <WorldIntegration/Components/AnimationCompositionPlayOptions.h>
#include <WorldIntegration/Components/AnimationCompositionShared.h>
#include <WorldIntegration/Components/AnimationCompositionStatus.h>
#include <WorldIntegration/Components/SkeletalMeshComponent.generated.h>
#include <WorldIntegration/Components/SkeletalMeshComponent.h>

namespace rocks::editor {

namespace ik_rig_preview_player {

// 섞지 않고 바꾼다.
AnimationCompositionBlendOverride Cut() noexcept {
    AnimationCompositionBlendOverride cut;
    cut.time = 0.0f;
    return cut;
}

} // namespace ik_rig_preview_player

void IkRigPreviewPlayer::Choose(AssetId asset, bool isComposition) noexcept {
    asset_ = asset;
    isComposition_ = isComposition;
    isChosen_ = true;
    seen_ = {};
}

Result<bool> IkRigPreviewPlayer::Prepare(SkeletalMeshComponent& mesh) noexcept {
    using Prepared = Result<bool>;
    const AssetId shown = mesh.GetSkinnedAsset().asset;
    if (isChosen_ || (isPut_ && !(shown == putMesh_))) {
        isChosen_ = false;
        putMesh_ = shown;
        hasPlayFailed_ = false;
        Result<void> put = Clear(mesh);
        if (put && !asset_.IsNull()) {
            isPut_ = true;
            isPutComposition_ = isComposition_;
            put = Put(mesh);
        }

        if (!put) {
            hasPlayFailed_ = true;
            return Prepared::Failure(put.Error());
        }

        return Prepared::Success(true);
    }

    return isPutComposition_ && !hasPlayFailed_ ? StartComposition(mesh) : Prepared::Success(false);
}

Result<void> IkRigPreviewPlayer::Clear(SkeletalMeshComponent& mesh) noexcept {
    const bool wasPut = isPut_;
    const bool wasComposition = isPutComposition_;
    isPut_ = false;
    isPutComposition_ = false;
    composition_.Reset();
    if (!wasPut) {
        return Result<void>::Success();
    }

    if (!wasComposition) {
        // 빈 애니메이션은 기준 자세다.
        return mesh.SetAnimation(SoftObjectRef<AnimationAsset>(allocator_));
    }

    if (!handle_.IsNull()) {
        // 메시를 바꾸며 이미 끝났을 수 있다.
        (void)mesh.StopAnimationComposition(handle_, ik_rig_preview_player::Cut());
        handle_ = {};
    }

    return mesh.SetPreviewSlot({});
}

Result<void> IkRigPreviewPlayer::Put(SkeletalMeshComponent& mesh) noexcept {
    if (isPutComposition_) {
        // 슬롯을 알아야 하므로 로드한 뒤 StartComposition이 시작한다.
        SoftObjectRef<AnimationComposition> composition(allocator_);
        auto assigned = composition.TryAssign(asset_, {});
        return assigned ? mesh.PreloadAnimationComposition(composition) : Move(assigned);
    }

    SoftObjectRef<AnimationAsset> played(allocator_);
    if (auto assigned = played.TryAssign(asset_, {}); !assigned) {
        return assigned;
    }

    if (auto started = mesh.PlayAnimation(played, true); !started) {
        return started;
    }

    // 로드하기 전이면 붙을 때 이 자리로 간다. 블렌드의 자리는 비율이고, 클립은 초다. 어느 것인지는
    // 로드해야 알지만, 새로 고른 것은 처음이고 메시만 바꾼 것은 앞에서 로드했다.
    const double position =
        seen_.isShown && isClip_ ? seen_.position * seen_.length : seen_.position;
    return mesh.SetPosition(static_cast<float>(position), false);
}

Result<bool> IkRigPreviewPlayer::StartComposition(SkeletalMeshComponent& mesh) noexcept {
    using Started = Result<bool>;
    if (mesh.LoadedSkinnedMesh() == nullptr) {
        return Started::Success(false);
    }

    auto loaded = mesh.LoadedAnimationComposition(asset_);
    if (!loaded) {
        if (loaded.Error() == ErrorCode::NotReady) {
            return Started::Success(false);
        }

        hasPlayFailed_ = true;
        return Started::Failure(loaded.Error());
    }

    const bool isPlaying = !handle_.IsNull() && mesh.FindAnimationComposition(handle_);
    if (isPlaying && loaded.Value() == composition_) {
        return Started::Success(false);
    }

    // 실패하면 다시 고르거나 메시가 바뀔 때까지 되풀이하지 않는다.
    hasPlayFailed_ = true;
    composition_ = Move(loaded.Value());
    SoftObjectRef<AnimationComposition> composition(allocator_);
    if (auto assigned = composition.TryAssign(asset_, {}); !assigned) {
        return Started::Failure(assigned.Error());
    }

    const Name slot = composition_->tracks.IsEmpty() ? Name{} : composition_->tracks[0].slot;
    if (auto shown = mesh.SetPreviewSlot(slot); !shown) {
        return Started::Failure(shown.Error());
    }

    AnimationCompositionPlayOptions options;
    options.startPosition = static_cast<float>(seen_.position) * composition_->length;
    options.resume = AnimationCompositionResume{
        .paused = true, .blend = ik_rig_preview_player::Cut(), .autoBlendOut = false};
    auto started = mesh.PlayAnimationComposition(composition, options);
    if (!started) {
        return Started::Failure(started.Error());
    }

    if (isPlaying) {
        // 슬롯 그룹이 바뀌었으면 런타임이 앞의 재생을 끊지 않는다.
        (void)mesh.StopAnimationComposition(handle_, ik_rig_preview_player::Cut());
    }

    handle_ = started.Value();
    hasPlayFailed_ = false;
    return Started::Success(true);
}

Result<void> IkRigPreviewPlayer::Follow(SkeletalMeshComponent& mesh,
                                        const AnimationBlendPlayStep& step) noexcept {
    if (!isPut_) {
        return Result<void>::Success();
    }

    Result<void> given = Result<void>::Success();
    if (isPutComposition_) {
        const auto status = mesh.FindAnimationComposition(handle_);
        if (!status || status->loading) {
            return given;
        }

        if (step.position) {
            given = mesh.SetAnimationCompositionPosition(
                handle_, static_cast<float>(*step.position * seen_.length), false);
        }

        // 같은 값을 다시 주면 시작점을 새로 잡아 자리의 반올림이 쌓인다.
        if (given && status->playRate != step.rate) {
            given = mesh.SetAnimationCompositionPlayRate(handle_, step.rate);
        }

        return given && status->paused == step.isPlaying
                   ? mesh.SetAnimationCompositionPaused(handle_, !step.isPlaying)
                   : Move(given);
    }

    if (step.position) {
        const double position = isClip_ ? *step.position * seen_.length : *step.position;
        given = mesh.SetPosition(static_cast<float>(position), false);
    }

    given = given ? mesh.SetPlayRate(step.rate) : Move(given);
    // 멈춘 동안 바꾼 반복도 컴포넌트에 가게 늘 부른다. Stop은 반복을 바꾸지 않는다.
    mesh.Play(step.isLooping);
    if (!step.isPlaying) {
        mesh.Stop();
    }

    return given;
}

const IkRigPreviewPlayback& IkRigPreviewPlayer::See(SkeletalMeshComponent& mesh,
                                                    const AnimationBlendPlayStep& step) noexcept {
    IkRigPreviewPlayback now;
    if (isPut_) {
        now.position = seen_.position;
        now.length = seen_.length;
        now.hasRootMotion = seen_.hasRootMotion;
        now.hasFailed = hasPlayFailed_;
        if (isPutComposition_) {
            SeeComposition(mesh, step, now);
        } else {
            SeeSingle(mesh, step, now);
        }
    }

    seen_ = now;
    return seen_;
}

void IkRigPreviewPlayer::SeeSingle(const SkeletalMeshComponent& mesh,
                                   const AnimationBlendPlayStep& step,
                                   IkRigPreviewPlayback& out) noexcept {
    const AnimationClipShared* const clip = mesh.LoadedClip();
    const AnimationBlendShared* const blend = mesh.LoadedAnimationBlend();
    // 메시와 스켈레톤이 다르거나 가산 클립이면 로드했어도 자세가 없다.
    out.isShown = (clip != nullptr || blend != nullptr) && mesh.HasClipBinding();
    out.hasFailed = hasPlayFailed_ || (mesh.LoadedSkinnedMesh() != nullptr &&
                                       !mesh.IsClipLoadPending() && !out.isShown);
    if (!out.isShown) {
        return;
    }

    isClip_ = clip != nullptr;
    const double position = static_cast<double>(mesh.Position());
    if (isClip_) {
        out.length = static_cast<double>(clip->playLength);
        out.position = out.length > 0.0 ? position / out.length : 0.0;
        out.hasRootMotion = clip->rootMotion.enable;
    } else {
        out.length = mesh.AnimationBlendLength();
        out.position = position;
        out.hasRootMotion = blend->hasRootMotion;
    }

    if (step.isPlaying && !step.position) {
        const bool isBack =
            step.rate < 0.0f ? out.position > seen_.position : out.position < seen_.position;
        out.hasLooped = step.isLooping && seen_.isShown && isBack;
        // 반복하지 않는 재생은 끝에서 컴포넌트가 스스로 멈춘다.
        out.hasEnded = !step.isLooping && !mesh.IsPlaying();
    }
}

void IkRigPreviewPlayer::SeeComposition(SkeletalMeshComponent& mesh,
                                        const AnimationBlendPlayStep& step,
                                        IkRigPreviewPlayback& out) noexcept {
    const auto status = mesh.FindAnimationComposition(handle_);
    out.isShown = status && !status->loading && mesh.LoadedSkinnedMesh() != nullptr;
    if (!out.isShown) {
        return;
    }

    out.length = static_cast<double>(composition_->length);
    out.position = out.length > 0.0 ? static_cast<double>(status->position) / out.length : 0.0;
    out.hasRootMotion = composition_->hasRootMotion;
    if (!step.isPlaying || !status->reachedEnd) {
        return;
    }

    out.hasEnded = !step.isLooping;
    if (step.isLooping) {
        // 섹션의 연결은 에셋대로 두고, 이어질 섹션이 없는 끝에서만 돌아간다. 다음 진행이 여기서
        // 간다.
        const float start = step.rate < 0.0f ? composition_->length : 0.0f;
        out.hasLooped = mesh.SetAnimationCompositionPosition(handle_, start, false).IsOk();
    }
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
