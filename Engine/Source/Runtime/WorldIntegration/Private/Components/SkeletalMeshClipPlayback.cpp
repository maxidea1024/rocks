#include <Animation/AnimationClip.generated.h>
#include <Animation/AnimationClip.h>
#include <AnimationRuntime/ClipEvaluation.h>
#include <AnimationRuntime/PoseBlend.h>
#include <AnimationRuntime/ClipPoseContext.h>
#include <AnimationRuntime/Pose.h>
#include <AnimationRuntime/RequiredBonesInput.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <World/Component.generated.h>
#include <World/ComponentValueChecks.h>
#include <World/Primitives/PrimitiveComponent.generated.h>
#include <World/SceneComponent.generated.h>
#include <WorldIntegration/Components/AnimationClipShared.h>
#include <WorldIntegration/Components/AnimationMode.generated.h>
#include <WorldIntegration/Components/KinematicBonesUpdateToPhysics.generated.h>
#include <WorldIntegration/Components/MeshComponent.generated.h>
#include <WorldIntegration/Components/PhysicsTransformUpdateMode.generated.h>
#include <WorldIntegration/Components/SkeletalMeshComponent.generated.h>
#include <WorldIntegration/Components/SkeletalMeshComponent.h>
#include <WorldIntegration/Components/SkinCacheUsage.generated.h>
#include <WorldIntegration/Components/SkinnedMeshComponent.generated.h>
#include <WorldIntegration/Components/VisibilityBasedPoseTick.generated.h>

namespace rocks {

namespace {

constexpr LogCategory LogSkeletalMeshClipPlayback{"WorldIntegration.SkeletalMeshClipPlayback"};

// UE FAnimationRuntime::AdvanceTime(AnimationRuntime.cpp:1562): 범위를 벗어나면 loop는 길이로
// 감고(음수는 길이를 더한다, 길이 0이면 0), 아니면 [0, 길이]로 자른다.
float AdvanceClipTime(bool looping, float move, float time, float length) noexcept {
    float next = time + move;
    if (next < 0.0f || next > length) {
        if (looping) {
            if (length != 0.0f) {
                next = math::Fmod(next, length);
                if (next < 0.0f) {
                    next += length;
                }
            } else {
                next = 0.0f;
            }
        } else {
            next = math::Clamp(next, 0.0f, length);
        }
    }

    return next;
}

} // namespace

bool SkeletalMeshComponent::CanUseSingleNodeApi(const char* api) const noexcept {
    if (!enableAnimation_) {
        Log::Warning(LogSkeletalMeshClipPlayback,
                     "{Api}: animation is disabled on skinned mesh {Mesh}", api,
                     GetSkinnedAsset().asset);
        return false;
    }

    if (!singleNodeActive_) {
        Log::Warning(LogSkeletalMeshClipPlayback,
                     "{Api}: skinned mesh {Mesh} is not playing in single-node mode (registered "
                     "with AnimationSingleNode)",
                     api, GetSkinnedAsset().asset);
        return false;
    }

    return true;
}

Result<void> SkeletalMeshComponent::SetAnimation(const SoftObjectRef<AnimationAsset>& clip,
                                                 float blendSeconds) noexcept {
    if (!math::IsFinite(blendSeconds) || blendSeconds < 0.0f) {
        return component_checks::Invalid();
    }

    if (auto valid = clip.Validate(); !valid) {
        return valid;
    }

    if (!CanUseSingleNodeApi("SetAnimation")) {
        return Result<void>::Success();
    }

    if (!(currentClip_ == clip)) {
        // 옛 클립의 활성 구간 이벤트를 끝낸다(UE 새 asset — 처리기는 아직 옛 클립을 본다). Ended
        // 처리기가 그 사이 클립을 바꿨으면 그 요청이 더 새것이라 이 호출은 거기서 끝난다.
        const uint32 serial = clipChangeSerial_;
        EndClipEvents(true);
        if (serial != clipChangeSerial_ || !singleNodeActive_) {
            return Result<void>::Success();
        }

        Array<Transform3f> previous(clipLocal_.GetAllocator());
        if (blendSeconds > 0.0f && clipPoseApplied_ && !clip.IsNull()) {
            const auto pose = !hasClipBinding_ && !clipBlendFrom_.IsEmpty() ? clipBlendFrom_.View()
                                                                            : clipLocal_.View();
            if (auto copied = previous.TryAppend(pose); !copied) {
                return copied;
            }
        }

        if (auto assigned = currentClip_.TryAssign(clip); !assigned) {
            return assigned;
        }

        ++clipChangeSerial_;
        const bool canAdvanceOutgoing =
            !previous.IsEmpty() && clipBlendFrom_.IsEmpty() && hasClipBinding_ && loadedClip_;
        ClearClipBlend();
        if (canAdvanceOutgoing) {
            clipBlendSource_ = loadedClip_;
            clipBlendBinding_ = Move(clipBinding_);
            clipBlendTime_ = clipTime_;
            clipBlendRate_ = clipPlaying_ ? clipPlayRate_ * loadedClip_->rateScale : 0.0f;
            clipBlendLooping_ = clipLooping_;
        }

        clipBlendFrom_ = Move(previous);
        clipBlendDuration_ = blendSeconds;
        clipBlendElapsed_ = 0.0f;

        // 새 클립을 로드하는 동안 마지막 표시 포즈를 유지한다.
        ReleaseClipLoad();
        loadedClip_.Reset();
        hasClipBinding_ = false;
        clipCurves_.Clear();
        RequestClipLoad();
    }

    // UE SetAnimationAsset(asset, false)(위치 0·rate 1) 뒤 SetPlaying(false).
    clipTime_ = 0.0f;
    clipPlayRate_ = 1.0f;
    clipLooping_ = false;
    clipPlaying_ = false;
    return Result<void>::Success();
}

Result<void> SkeletalMeshComponent::PlayAnimation(const SoftObjectRef<AnimationAsset>& clip,
                                                  bool looping, float blendSeconds) noexcept {
    if (!enableAnimation_) {
        Log::Warning(LogSkeletalMeshClipPlayback,
                     "PlayAnimation: animation is disabled on skinned mesh {Mesh}",
                     GetSkinnedAsset().asset);
        return Result<void>::Success();
    }

    SetAnimationMode(rocks::AnimationMode::AnimationSingleNode);
    if (auto set = SetAnimation(clip, blendSeconds); !set) {
        return set;
    }

    Play(looping);
    return Result<void>::Success();
}

void SkeletalMeshComponent::Play(bool looping) noexcept {
    if (!CanUseSingleNodeApi("Play")) {
        return;
    }

    clipPlaying_ = true;
    clipLooping_ = looping;
}

void SkeletalMeshComponent::Stop() noexcept {
    if (!CanUseSingleNodeApi("Stop")) {
        return;
    }

    clipPlaying_ = false;
}

bool SkeletalMeshComponent::IsPlaying() const noexcept {
    return singleNodeActive_ && clipPlaying_;
}

bool SkeletalMeshComponent::IsLooping() const noexcept {
    return singleNodeActive_ && clipLooping_;
}

Result<void> SkeletalMeshComponent::SetPosition(float seconds, bool fireEvents) noexcept {
    if (!math::IsFinite(seconds)) {
        return component_checks::Invalid();
    }

    if (!CanUseSingleNodeApi("SetPosition")) {
        return Result<void>::Success();
    }

    const float previous = clipTime_;
    clipTime_ = seconds;
    ClampClipTime();
    // UE SetPositionWithPreviousTime(AnimSingleNodeInstance.cpp:373–391): 이전 → 새 위치 구간만
    // (loop 없이) 담아 바로 낸다. suppressNotifyEventDispatch·일시정지와 상관없다.
    if (fireEvents) {
        DispatchClipEvents(previous, clipTime_ - previous, false);
    }

    return Result<void>::Success();
}

float SkeletalMeshComponent::Position() const noexcept {
    return singleNodeActive_ ? clipTime_ : 0.0f;
}

Result<void> SkeletalMeshComponent::SetPlayRate(float rate) noexcept {
    if (!math::IsFinite(rate)) {
        return component_checks::Invalid();
    }

    if (!CanUseSingleNodeApi("SetPlayRate")) {
        return Result<void>::Success();
    }

    clipPlayRate_ = rate;
    return Result<void>::Success();
}

float SkeletalMeshComponent::PlayRate() const noexcept {
    return singleNodeActive_ ? clipPlayRate_ : 0.0f;
}

Result<void> SkeletalMeshComponent::OverrideAnimationData(const SoftObjectRef<AnimationAsset>& clip,
                                                          bool looping, bool playing,
                                                          float position, float rate) noexcept {
    if (!math::IsFinite(position) || !math::IsFinite(rate)) {
        return component_checks::Invalid();
    }

    if (!enableAnimation_) {
        Log::Warning(LogSkeletalMeshClipPlayback,
                     "OverrideAnimationData: animation is disabled on skinned mesh {Mesh}",
                     GetSkinnedAsset().asset);
        return Result<void>::Success();
    }

    if (auto set = SetAnimationToPlay(clip); !set) {
        return set;
    }

    Change(initialLooping_, looping);
    Change(initialPlaying_, playing);
    Change(initialPosition_, position);
    Change(initialPlayRate_, rate);
    // UE: SetAnimationMode(AnimationSingleNode) 뒤 TickAnimation(0)·RefreshBoneTransforms.
    SetAnimationMode(rocks::AnimationMode::AnimationSingleNode);
    if (singleNodeActive_ && LeaderPoseComponent().IsNull()) {
        EvaluateSingleNodePose();
    }

    return Result<void>::Success();
}

void SkeletalMeshComponent::ClampClipTime() noexcept {
    // UE SetPositionWithPreviousTime: [0, 길이]. 사본이 없으면 붙을 때 자른다.
    if (loadedClip_) {
        clipTime_ = math::Clamp(clipTime_, 0.0f, loadedClip_->playLength);
    }
}

void SkeletalMeshComponent::OnPoseTick(const TickContext& context) noexcept {
    // UE ShouldUpdateTransform(:1880): 뼈대 갱신 건너뜀이면 평가하지 않는다. 끈 애니메이션도 내장
    // 애니메이션을 돌리지 않는다(외부 체계가 pose를 쓴다 — 38.9절).
    if (!singleNodeActive_ || !enableAnimation_ || noSkeletonUpdate_) {
        return;
    }

    // UE ShouldTickPose(:1915): 일시정지면 시간만 진행하지 않고 pose는 지금 시간으로 평가한다
    // (RefreshBoneTransforms). 진행은 UE TickAnimation(DeltaTime × GlobalAnimRateScale)이다.
    const float startTime = clipTime_;
    float move = 0.0f;
    if (!pauseAnims_) {
        const float delta = static_cast<float>(context.deltaSeconds) * globalAnimRateScale_;
        move = AdvanceClip(delta);
        if (hasClipBinding_ && !clipBlendFrom_.IsEmpty()) {
            clipBlendElapsed_ += delta;
            if (clipBlendSource_) {
                clipBlendTime_ = AdvanceClipTime(clipBlendLooping_, delta * clipBlendRate_,
                                                 clipBlendTime_, clipBlendSource_->playLength);
            }
        }
    }

    EvaluateSingleNodePose();
    // 이벤트는 진행·평가 뒤다(UE TriggerAnimNotifies — 처리기가 이번 pose를 본다). 일시정지는
    // TickAnimation이 없어 발행도 없고(UE ShouldTickPose :1915), suppressNotifyEventDispatch면 이
    // 프레임 구간을 버린다(활성 구간은 그대로).
    if (!pauseAnims_ && !suppressNotifyEventDispatch_) {
        DispatchClipEvents(startTime, move, clipLooping_);
    }
}

float SkeletalMeshComponent::AdvanceClip(float deltaSeconds) noexcept {
    // 클립 사본이 없으면 진행하지 않는다(UE CurrentAsset 없음).
    if (!loadedClip_) {
        return 0.0f;
    }

    // UE UpdateAssetPlayer(AnimSingleNodeInstanceProxy.cpp:597–613): 재생 중이 아니면 rate 0으로
    // 진행(pose는 평가한다), 진행량 = delta × rate × RateScale. loop가 아니면 진행 전 시간이 끝
    // (정방향 ≥ 길이, 역방향 ≤ 0)이면 멈춘다 — 끝에 닿은 다음 프레임이다(UE는 tick record를 넣은
    // 뒤 진행 전 CurrentTime을 본다).
    const float length = loadedClip_->playLength;
    const float combinedRate = (clipPlaying_ ? clipPlayRate_ : 0.0f) * loadedClip_->rateScale;
    const bool reachedEnd = !clipLooping_ && ((combinedRate < 0.0f && clipTime_ <= 0.0f) ||
                                              (combinedRate > 0.0f && clipTime_ >= length));
    const float move = deltaSeconds * combinedRate;
    clipTime_ = AdvanceClipTime(clipLooping_, move, clipTime_, length);
    if (reachedEnd) {
        clipPlaying_ = false;
    }

    return move;
}

Result<void> SkeletalMeshComponent::EnsureClipRequiredBones() noexcept {
    const SkinnedMeshShared* mesh = LoadedSkinnedMesh();
    // 렌더 몫이 없는 메시는 모든 본이다(LOD 표지 0).
    const int32 lodCount = static_cast<int32>(mesh->lods.Size());
    int32 lod = PredictedLod();
    lod = lodCount == 0 ? 0 : (lod < 0 ? 0 : (lod >= lodCount ? lodCount - 1 : lod));
    if (lod == clipRequiredLod_ && BoneVisibilityVersion() == clipRequiredVisibility_ &&
        VisibilityBasedPoseTick() == clipRequiredPoseTick_) {
        return Result<void>::Success();
    }

    // 숨은 본(명시·부모 숨김)은 평가에서 뺀다(UE ExcludeHiddenBones :2296–2322). 단
    // AlwaysTickPoseAndRefreshBones(기본값)는 숨은 본도 평가한다(부착·본 질의가 따라간다).
    clipExcludedBones_.Clear();
    const Span<const BoneVisibility> visibility =
        VisibilityBasedPoseTick() == rocks::VisibilityBasedPoseTick::AlwaysTickPoseAndRefreshBones
            ? Span<const BoneVisibility>()
            : BoneVisibilityStates();
    for (usize bone = 0; bone < visibility.Size() && bone < mesh->bones.BoneCount(); ++bone) {
        if (visibility[bone] != BoneVisibility::Visible) {
            if (auto pushed = clipExcludedBones_.TryPushBack(static_cast<uint16>(bone)); !pushed) {
                return pushed;
            }
        }
    }

    RequiredBonesInput input;
    input.lodRequiredBones = lodCount == 0
                                 ? clipAllBones_.View()
                                 : mesh->lods[static_cast<usize>(lod)].requiredBones.View();
    input.excludedBones = clipExcludedBones_.View();
    if (auto built = BuildRequiredBones(mesh->bones, input, clipRequired_); !built) {
        return built;
    }

    // 칸 계약(AnimationRuntime 3.5절 — Pose::Reset): 필요 본이 바뀌면 local을 기준 local로 다시
    // 채운다. 평가 목록에서 빠진 본(component 목록의 소켓 본 등)이 옛 애니메이션 local을 쓰지 않게.
    const Span<const Transform3f> reference = mesh->bones.ReferenceLocal();
    for (usize bone = 0; bone < clipLocal_.Size() && bone < reference.Size(); ++bone) {
        clipLocal_[bone] = reference[bone];
    }

    clipRequiredLod_ = lod;
    clipRequiredVisibility_ = BoneVisibilityVersion();
    clipRequiredPoseTick_ = VisibilityBasedPoseTick();
    return Result<void>::Success();
}

void SkeletalMeshComponent::EvaluateSingleNodePose() noexcept {
    const SkinnedMeshShared* mesh = LoadedSkinnedMesh();
    const Span<Transform3f> component = MutableComponentSpace();
    if (mesh == nullptr || component.Size() != mesh->bones.BoneCount()) {
        return;
    }

    // binding이 없거나(클립 로드 전·스켈레톤 불일치·가산) forceRefPose면 참조 pose다.
    if (!hasClipBinding_ || !loadedClip_ || forceRefPose_) {
        clipCurves_.Clear();
        if (forceRefPose_ || loadedClip_ || clipBlendFrom_.IsEmpty()) {
            RestoreReferencePose();
        }

        return;
    }

    if (auto ensured = EnsureClipRequiredBones(); !ensured) {
        Log::Warning(LogSkeletalMeshClipPlayback,
                     "Animation {Asset} required bones could not be built: {Error}",
                     currentClip_.asset, ErrorCodeName(ensured.Error()));
        return;
    }

    const AnimationClipShared& clip = *loadedClip_;
    // root 고정은 클립 rootMotion.enable·forceRootLock이 정한다(UE FAnimExtractContext(…,
    // Sequence->bEnableRootMotion)). 추출한 root motion은 쓰지 않는다(UE 기본
    // RootMotionFromMontagesOnly). component 칸은 작업 버퍼로 쓰고 아래에서 다시 채운다.
    ClipPoseContext context;
    context.seconds = clipTime_;
    context.interpolation = clip.interpolation;
    context.rootMotion = clip.rootMotion;
    context.extractRootMotion = true;
    EvaluateClipPose(mesh->bones, clipBinding_, clip.playback, clipRequired_, context,
                     clipLocal_.View(), component);
    if (clipBlendFrom_.Size() == clipLocal_.Size() && clipBlendElapsed_ < clipBlendDuration_) {
        if (clipBlendSource_) {
            ClipPoseContext outgoing;
            outgoing.seconds = clipBlendTime_;
            outgoing.interpolation = clipBlendSource_->interpolation;
            outgoing.rootMotion = clipBlendSource_->rootMotion;
            outgoing.extractRootMotion = true;
            EvaluateClipPose(mesh->bones, clipBlendBinding_, clipBlendSource_->playback,
                             clipRequired_, outgoing, clipBlendFrom_.View(), component);
        }

        const float alpha = math::SmoothStep(0.0f, clipBlendDuration_, clipBlendElapsed_);
        BlendTwoPoses(clipLocal_.View(), clipBlendFrom_.View(), alpha, clipRequired_.Evaluate(),
                      clipLocal_.View());
    } else {
        ClearClipBlend();
    }

    FillComponentSpace(mesh->bones, clipLocal_.View(), clipRequired_.Component(), component);
    clipPoseApplied_ = true;
    MarkSkinningDirty();
    InvalidateBounds();
    NotifyChildSocketsChanged();

    // 커브(UE allowAnimCurveEvaluation): 이름 순 묶음으로 둔다(morph 갈래가 읽는다). 용량은
    // binding 때 잡았다.
    clipCurves_.Clear();
    if (!allowAnimCurveEvaluation_) {
        return;
    }

    EvaluateClipCurves(clip.playback, clipTime_, clipCurveValues_.View());
    for (usize curve = 0; curve < clipCurveValues_.Size(); ++curve) {
        if (auto set =
                clipCurves_.TrySet(clip.playback.curves[curve].name, clipCurveValues_[curve]);
            !set) {
            Log::Warning(LogSkeletalMeshClipPlayback,
                         "Animation {Asset} curves could not be stored: {Error}",
                         currentClip_.asset, ErrorCodeName(set.Error()));
            clipCurves_.Clear();
            return;
        }
    }
}

void SkeletalMeshComponent::ClearClipBlend() noexcept {
    clipBlendFrom_.Clear();
    if (clipBlendSource_) {
        clipBlendSource_.Reset();
        clipBlendBinding_ = ClipBinding(clipLocal_.GetAllocator());
    }
}

void SkeletalMeshComponent::RestoreReferencePose() noexcept {
    if (!clipPoseApplied_) {
        return;
    }

    clipPoseApplied_ = false;
    const SkinnedMeshShared* mesh = LoadedSkinnedMesh();
    const Span<Transform3f> component = MutableComponentSpace();
    if (mesh == nullptr || component.Size() != mesh->bones.BoneCount()) {
        return;
    }

    const Span<const Transform3f> reference = mesh->bones.ReferenceComponent();
    for (usize bone = 0; bone < component.Size(); ++bone) {
        component[bone] = reference[bone];
    }

    MarkSkinningDirty();
    InvalidateBounds();
    NotifyChildSocketsChanged();
}

} // namespace rocks
