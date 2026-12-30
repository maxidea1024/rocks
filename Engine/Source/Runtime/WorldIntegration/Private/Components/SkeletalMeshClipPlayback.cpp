#include <Animation/AnimationClip.generated.h>
#include <Animation/AnimationClip.h>
#include <AnimationRuntime/Attributes/AnimationAttributeBlendModeTable.h>
#include <AnimationRuntime/Attributes/ClipAttributeEvaluation.h>
#include <AnimationRuntime/ClipEvaluation.h>
#include <AnimationRuntime/ClipPoseContext.h>
#include <AnimationRuntime/CurveBlend.h>
#include <AnimationRuntime/Pose.h>
#include <AnimationRuntime/RequiredBonesInput.h>
#include <Base/Compiler.h>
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

#include "SkeletalMeshAnimationCompositions.h"
#include "SkeletalMeshBlendPlayback.h"
#include "SkeletalMeshGivenPose.h"
#include "SkeletalMeshPostProcess.h"
#include "SkeletalMeshPreviewBase.h"
#include "SkeletalMeshPreviewPose.h"

namespace rocks {

namespace {

constexpr LogCategory LogSkeletalMeshClipPlayback{"WorldIntegration.SkeletalMeshClipPlayback"};

// 메시 본 하나를 bones에 더한다. leaderBones가 있으면 leader의 본 번호로 바꾸고, 짝이 없으면
// 건너뛴다. 오류: 할당 실패.
Result<void> AppendRequiredBone(int32 bone, const Span<const int32>* leaderBones,
                                Array<uint16>& bones) noexcept {
    if (bone >= 0 && leaderBones != nullptr) {
        const usize index = static_cast<usize>(bone);
        bone = index < leaderBones->Size() ? (*leaderBones)[index] : -1;
    }

    return bone < 0 ? Result<void>::Success() : bones.TryPushBack(static_cast<uint16>(bone));
}

// 이 LOD의 섹션이 쓰는 천의 충돌체 본을 더한다. 오류: 할당 실패.
Result<void> AppendClothCollisionBones(const SkinnedMeshShared& mesh, int32 lod,
                                       const Span<const int32>* leaderBones,
                                       Array<uint16>& bones) noexcept {
    for (const auto& data : mesh.lods[static_cast<usize>(lod)].clothDataIndices) {
        if (static_cast<usize>(data) >= mesh.cloth.Size()) {
            continue;
        }

        for (const int32 bone : mesh.cloth[static_cast<usize>(data)].collision.usedBones) {
            if (auto appended = AppendRequiredBone(bone, leaderBones, bones); !appended) {
                return appended;
            }
        }
    }

    return Result<void>::Success();
}
} // namespace

bool SkeletalMeshComponent::CanUseSingleNodeApi(const char* api) const noexcept {
    if (!enableAnimation_) {
        Log::Warning(LogSkeletalMeshClipPlayback,
                     "{Api}: animation is disabled on skinned mesh {Mesh}", api,
                     GetSkinnedAsset().asset);
        return false;
    }

    if (givenPose_) {
        Log::Warning(LogSkeletalMeshClipPlayback,
                     "{Api}: another component provides the pose of skinned mesh {Mesh}", api,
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

Result<void>
SkeletalMeshComponent::SetAnimation(const SoftObjectRef<AnimationAsset>& clip) noexcept {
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

        if (auto assigned = currentClip_.TryAssign(clip); !assigned) {
            return assigned;
        }

        ++clipChangeSerial_;

        // 옛 요청·사본·binding을 놓고 새 클립을 요청한다(로드 전 pose는 참조 pose). 지금 보이는
        // pose와 커브는 다음 평가가 바꾼다. 관성 블렌드가 거기에서 잇는다.
        ReleaseClipLoad();
        ReleaseLoadedAnimation();
        RequestClipLoad();
    }

    // UE SetAnimationAsset(asset, false)(위치 0·rate 1) 뒤 SetPlaying(false).
    clipTime_ = 0.0f;
    clipPlayRate_ = 1.0f;
    clipLooping_ = false;
    clipPlaying_ = false;
    // 블렌드는 같은 에셋을 다시 넣어도 입력과 완화를 처음부터 한다.
    blendInput_ = Vec2();
    ResetBlendClock();
    RestartBlend();
    return Result<void>::Success();
}

Result<void> SkeletalMeshComponent::PlayAnimation(const SoftObjectRef<AnimationAsset>& clip,
                                                  bool looping) noexcept {
    if (!enableAnimation_) {
        Log::Warning(LogSkeletalMeshClipPlayback,
                     "PlayAnimation: animation is disabled on skinned mesh {Mesh}",
                     GetSkinnedAsset().asset);
        return Result<void>::Success();
    }

    if (givenPose_) {
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    SetAnimationMode(rocks::AnimationMode::AnimationSingleNode);
    if (auto set = SetAnimation(clip); !set) {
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
    // 건너뛴 시간을 보간하지 않는다.
    needsFreshPose_ = true;
    Span<const AnimationBlendSamplePlayback> samples;
    if (LoadedAnimationBlend() != nullptr) {
        blendPlayback_->SetPosition(clipTime_);
        samples = blendPlayback_->Samples();
    }

    // UE SetPositionWithPreviousTime(AnimSingleNodeInstance.cpp:373–391): 이전 → 새 위치 구간만
    // (loop 없이) 담아 바로 낸다. suppressNotifyEventDispatch·일시정지와 상관없다.
    if (fireEvents) {
        DispatchClipEvents({previous, clipTime_, 0}, samples);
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

    // 쓰기 전에 실패하면 아무것도 바꾸지 않는다. 클립을 쓴 뒤의 통지 오류는 나머지를 마치고
    // 돌려준다.
    if (auto ready = CheckNotifyAccess(); !ready) {
        return ready;
    }

    auto set = SetAnimationToPlay(clip);
    if (!(animationToPlay_ == clip)) {
        return set;
    }

    StoreOnly(&SkeletalMeshComponent::AssignInitialLooping, looping);
    StoreOnly(&SkeletalMeshComponent::AssignInitialPlaying, playing);
    StoreOnly(&SkeletalMeshComponent::AssignInitialPosition, position);
    StoreOnly(&SkeletalMeshComponent::AssignInitialPlayRate, rate);
    // UE SetAnimationAsset은 입력을 0으로 되돌린다. 앞 에셋의 입력으로 시작하지 않게 한다.
    StoreOnly(&SkeletalMeshComponent::AssignInitialBlendInput, Vec2());
    // UE: SetAnimationMode(AnimationSingleNode) 뒤 TickAnimation(0)·RefreshBoneTransforms.
    SetAnimationMode(rocks::AnimationMode::AnimationSingleNode);
    RefreshBoneTransforms();
    return set;
}

void SkeletalMeshComponent::RefreshBoneTransforms() noexcept {
    if ((singleNodeActive_ || HasGivenPose() || IsAnimationGraphPlaying() || RunsPostProcess()) &&
        LeaderPoseComponent().IsNull()) {
        EvaluateAnimationPose();
        RefreshMorphTargets();
    }
}

void SkeletalMeshComponent::ClampClipTime() noexcept {
    // UE SetPositionWithPreviousTime: [0, 길이]. 사본이 없으면 붙을 때 자른다.
    if (const Optional<float> length = AnimationLength(); length) {
        clipTime_ = math::Clamp(clipTime_, 0.0f, *length);
    }
}

ClipTravel SkeletalMeshComponent::AdvanceSingleNode(double deltaSeconds) noexcept {
    // UE UpdateAssetPlayer(AnimSingleNodeInstanceProxy.cpp:597–613): 재생 중이 아니면 rate 0으로
    // 진행한다(pose는 평가하고 블렌드는 입력과 가중을 이어서 완화한다). loop가 아니면 진행 전
    // 위치가 끝(정방향 ≥ 끝, 역방향 ≤ 처음)일 때 멈춘다 — 끝에 닿은 다음 프레임이다(UE는 tick
    // record를 넣은 뒤 진행 전 CurrentTime을 본다).
    const float playRate = clipPlaying_ ? clipPlayRate_ : 0.0f;
    const auto stopAtEnd = [&](double rate, double position, double length) noexcept {
        const bool reachedEnd =
            (rate < 0.0 && position <= 0.0) || (rate > 0.0 && position >= length);
        clipPlaying_ = clipPlaying_ && (clipLooping_ || !reachedEnd);
    };
    if (!loadedClip_) {
        // 블렌드의 완화는 배율의 부호와 상관없이 흐른 시간만큼 진행한다.
        const float signedRate = deltaSeconds < 0.0 ? -playRate : playRate;
        stopAtEnd(signedRate, blendPlayback_->Position(), 1.0);
        blendPlayback_->Advance(math::Abs(deltaSeconds), signedRate, clipLooping_);
        clipTime_ = static_cast<float>(blendPlayback_->Position());
        blendLoops_ += blendPlayback_->AdvancedLoops();
#if ROCKS_WITH_EDITOR_DATA
        if (previewBase_ && blendPlayback_->IsAdditive()) {
            previewBase_->Advance(deltaSeconds * static_cast<double>(playRate));
        }
#endif
        return {};
    }

    // 진행량 = delta × rate × RateScale이다. 큰 두 배율의 곱이 float에서는 무한대가 될 수 있다.
    const double combinedRate =
        static_cast<double>(playRate) * static_cast<double>(loadedClip_->rateScale);
    stopAtEnd(combinedRate, clipTime_, loadedClip_->playLength);
    ClipTravel travel =
        MoveClipTime(clipTime_, deltaSeconds * combinedRate, loadedClip_->playLength, clipLooping_);
    // 다음 진행의 시작과 같은 값이어야 두 구간의 사이에서 이벤트를 잃지 않는다.
    clipTime_ = static_cast<float>(travel.endSeconds);
    travel.endSeconds = static_cast<double>(clipTime_);
    return travel;
}

int32 SkeletalMeshComponent::ClipRequiredLod() const noexcept {
    // 렌더 몫이 없는 메시는 모든 본이다(LOD 표지 0).
    const int32 lodCount = NumLods();
    return lodCount == 0 ? 0 : math::Clamp(PredictedLod(), 0, lodCount - 1);
}

bool SkeletalMeshComponent::HasCurrentRequiredBones() const noexcept {
    return ClipRequiredLod() == clipRequiredLod_ && RenderLod() == clipRequiredRenderLod_ &&
           BoneVisibilityVersion() == clipRequiredVisibility_ &&
           VisibilityBasedPoseTick() == clipRequiredPoseTick_ &&
           FollowerRevision() == clipRequiredFollowers_;
}

Result<void> SkeletalMeshComponent::EnsureClipRequiredBones() noexcept {
    if (HasCurrentRequiredBones()) {
        return Result<void>::Success();
    }

    const SkinnedMeshShared* mesh = LoadedSkinnedMesh();
    const int32 lod = ClipRequiredLod();
    const usize boneCount = mesh->bones.BoneCount();
    if (clipLocal_.Size() != boneCount) {
        clipLocalShown_ = false;
        if (auto sized = clipLocal_.TryResize(boneCount); !sized) {
            return sized;
        }
    }

    if (clipAllBones_.Size() != boneCount) {
        if (auto sized = clipAllBones_.TryResize(boneCount); !sized) {
            return sized;
        }

        for (usize bone = 0; bone < boneCount; ++bone) {
            clipAllBones_[bone] = static_cast<uint16>(bone);
        }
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

    if (auto collected = CollectClipExtraBones(); !collected) {
        return collected;
    }

    if (auto collected = CollectClipComponentBones(lod); !collected) {
        return collected;
    }

    RequiredBonesInput input;
    input.extraBones = clipExtraBones_.View();
    input.lodRequiredBones = mesh->lods.IsEmpty()
                                 ? clipAllBones_.View()
                                 : mesh->lods[static_cast<usize>(lod)].requiredBones.View();
    input.excludedBones = clipExcludedBones_.View();
    input.componentBones = clipComponentBones_.View();
    if (auto built = BuildRequiredBones(mesh->bones, input, clipRequired_); !built) {
        return built;
    }

    // 칸 계약(AnimationRuntime 3.5절 — Pose::Reset): 필요 본이 바뀌면 local을 기준 local로 다시
    // 채운다. 평가 목록에서 빠진 본(component 목록의 소켓 본 등)이 옛 애니메이션 local을 쓰지 않게.
    // 빠진 본의 속성도 남기지 않는다.
    clipLocalShown_ = false;
    clipChannels_.attributes.Clear();
    const Span<const Transform3f> reference = mesh->bones.ReferenceLocal();
    for (usize bone = 0; bone < boneCount; ++bone) {
        clipLocal_[bone] = reference[bone];
    }

    clipRequiredLod_ = lod;
    clipRequiredRenderLod_ = RenderLod();
    clipRequiredVisibility_ = BoneVisibilityVersion();
    clipRequiredPoseTick_ = VisibilityBasedPoseTick();
    clipRequiredFollowers_ = FollowerRevision();
    return Result<void>::Success();
}

Result<void> SkeletalMeshComponent::CollectClipExtraBones() noexcept {
    clipExtraBones_.Clear();
    const SkinnedMeshShared* mesh = LoadedSkinnedMesh();
    if (mesh->lods.IsEmpty()) {
        // 렌더 몫이 없는 메시는 모든 본을 계산한다.
        return Result<void>::Success();
    }

    // UE GetPhysicsRequiredBones: 메시에 있는 body 본이다. 물리 상태가 있는지는 보지 않는다.
    if (const PhysicsAssetShared* asset = GetPhysicsAsset(); asset != nullptr) {
        for (const PhysicsAssetBodyShared& body : asset->bodies) {
            if (auto appended = AppendRequiredBone(mesh->bones.FindBone(body.boneName), nullptr,
                                                   clipExtraBones_);
                !appended) {
                return appended;
            }
        }
    }

    if (auto cloth = AppendClothCollisionBones(*mesh, RenderLod(), nullptr, clipExtraBones_);
        !cloth) {
        return cloth;
    }

    return AppendFollowerRequiredBones(clipExtraBones_);
}

Result<void> SkeletalMeshComponent::CollectClipComponentBones(int32 lod) noexcept {
    clipComponentBones_.Clear();
    const SkinnedMeshShared* mesh = LoadedSkinnedMesh();
    if (mesh->lods.IsEmpty()) {
        return Result<void>::Success();
    }

    const int32 renderLod = RenderLod();
    if (renderLod != lod) {
        const Span<const uint16> drawn = mesh->lods[static_cast<usize>(renderLod)].boneMap.View();
        if (auto appended = clipComponentBones_.TryAppend(drawn); !appended) {
            return appended;
        }
    }

    return AppendFollowerDrawnBones(clipComponentBones_);
}

Result<void>
SkeletalMeshComponent::AppendRequiredBonesForLeader(Array<uint16>& bones) const noexcept {
    const SkinnedMeshShared* mesh = LoadedSkinnedMesh();
    const int32 lod = RenderLod();
    if (mesh == nullptr || lod < 0 || static_cast<usize>(lod) >= mesh->lods.Size() ||
        mesh->lods[static_cast<usize>(lod)].clothDataIndices.IsEmpty()) {
        return Result<void>::Success();
    }

    const Span<const int32> leaderBones = LeaderBoneMap();
    for (const uint16 bone : mesh->lods[static_cast<usize>(lod)].requiredBones) {
        if (auto appended = AppendRequiredBone(bone, &leaderBones, bones); !appended) {
            return appended;
        }
    }

    return AppendClothCollisionBones(*mesh, lod, &leaderBones, bones);
}

bool SkeletalMeshComponent::ComputeAnimationPose() noexcept {
    const SkinnedMeshShared* mesh = LoadedSkinnedMesh();
    const Span<Transform3f> component = MutableComponentSpace();
    if (mesh == nullptr || component.Size() != mesh->bones.BoneCount()) {
        return false;
    }

    // 평가는 필요 뼈만 쓰므로 섞기 결과를 먼저 애니메이션 pose로 되돌린다(Tick 밖 평가가 섞인 값을
    // 빠진 뼈에 남겨 다음 섞기의 입력이 되지 않게 — PhysicsModule 9.5절 PH9d2).
    RestoreAnimationPose();

    // 단일 클립의 binding이 없고(클립 로드 전·스켈레톤 불일치·가산) 그래프도 컴포지션도 관성
    // 블렌드도 없거나, forceRefPose면 참조 pose다. 편집 미리 보기가 옮긴 본은 참조 pose 위에도
    // 더한다. 방금 모두 뺐으면 여기서 참조 pose로 돌아간다.
    const bool movesBones = previewPose_ && !previewPose_->offsets.IsEmpty();
    if (forceRefPose_ || (!NeedsPoseEvaluation() && !movesBones)) {
        if (!movesBones) {
            previewPose_.Reset();
        }

        clipChannels_.Clear();
        RestoreReferencePose();
        return false;
    }

    // 관성 블렌드를 시작하면 마지막으로 계산한 pose에서 잇는다. 보간하는 동안 보이는 pose는 그것을
    // 따라가므로 함께 이어진다. 필요 본이 바뀌면 clipLocal_이 기준 pose로
    // 바뀌므로 그 전에 넣는다. 그래프를 재생하면 컴포지션의 요청은 갱신할 때 Slot 노드가 읽는다.
    const bool playsGraph = IsAnimationGraphPlaying();
    if (!playsGraph) {
        TakeCompositionInertialRequests();
    }

    const bool hasLocalPose = clipLocalShown_;
    if (hasLocalPose && postProcess_ && postProcess_->isShown) {
        // 관성은 후처리 앞에 있으므로 고치기 전의 pose에서 잇는다. 아니면 후처리가 두 번 들어간다.
        SeedInertialPose(*mesh, postProcess_->inputLocal.View(),
                         postProcess_->inputChannels.curves);
    } else if (hasLocalPose) {
        SeedInertialPose(*mesh, clipLocal_.View(), clipChannels_.curves);
    }

    if (auto ensured = EnsureClipRequiredBones(); !ensured) {
        Log::Warning(LogSkeletalMeshClipPlayback,
                     "Required bones of skinned mesh {Mesh} could not be built: {Error}",
                     GetSkinnedAsset().asset, ErrorCodeName(ensured.Error()));
        return false;
    }

    if (!hasLocalPose) {
        clipChannels_.Clear();
        SeedInertialPose(*mesh, mesh->bones.ReferenceLocal(), clipChannels_.curves);
    }

    constexpr bool UsesBaseCurves = true;
    if (playsGraph) {
        constexpr bool IsQuery = false;
        if (auto evaluated = EvaluateAnimationGraph(*mesh, clipRequired_, IsQuery,
                                                    clipLocal_.View(), clipChannels_);
            !evaluated) {
            // 화면에는 앞 pose가 남는다.
            Log::Warning(LogSkeletalMeshClipPlayback,
                         "Animation graph {Asset} could not be evaluated: {Error}",
                         animationGraph_.asset, ErrorCodeName(evaluated.Error()));
            return false;
        }
    } else if (auto evaluated = EvaluateLocalPose(*mesh, clipRequired_, clipLocal_.View(),
                                                  component, clipChannels_, UsesBaseCurves);
               !evaluated) {
        Log::Warning(LogSkeletalMeshClipPlayback,
                     "Animation compositions on skinned mesh {Mesh} could not be applied to the "
                     "pose: {Error}",
                     GetSkinnedAsset().asset, ErrorCodeName(evaluated.Error()));
    }

    ApplyInertialPose(*mesh);

    // 커브(UE allowAnimCurveEvaluation)는 morph 갈래가 읽는다.
    if (!allowAnimCurveEvaluation_) {
        clipChannels_.curves.Clear();
    }

    ApplyPostProcess(*mesh);
    TakeAttributeMotion();
    return true;
}

void SkeletalMeshComponent::FillAnimationPose(const SkinnedMeshShared& mesh,
                                              Span<Transform3f> component) noexcept {
#if ROCKS_WITH_EDITOR_DATA
    if (previewPose_) {
        const Span<const uint16> bones =
            previewPose_->changed ? clipAllBones_.View() : clipRequired_.Component();
        previewPose_->Fill(mesh.bones, bones, ShownLocalPose(), component);
        previewPose_->changed = false;
        if (previewPose_->offsets.IsEmpty()) {
            previewPose_.Reset();
        }

        return;
    }
#endif

    FillComponentSpace(mesh.bones, ShownLocalPose(), clipRequired_.Component(), component);
}

Result<void> SkeletalMeshComponent::EvaluateLocalPose(
    const SkinnedMeshShared& mesh, const RequiredBones& required, Span<Transform3f> local,
    Span<Transform3f> component, PoseChannels& channels, bool usesBaseCurves) noexcept {
    const auto evaluateBase = [&]() noexcept {
        EvaluateBasePose(mesh, required, local, component);
        channels.curves.Clear();
        EvaluateBaseAttributes(required, channels.attributes);
        if (usesBaseCurves) {
            EvaluateBaseCurves(channels.curves);
        }
    };

    if (!animationCompositions_ || animationCompositions_->IsIdle()) {
        evaluateBase();
        return Result<void>::Success();
    }

    auto covered = animationCompositions_->PrepareLayers(*this, mesh);
    if (!covered) {
        evaluateBase();
        return Result<void>::Failure(covered.Error());
    }

    // 재생이 온몸을 덮으면 바탕을 계산하지 않는다(UE FAnimNode_Slot::Evaluate_AnyThread).
    if (covered.Value()) {
        channels.Clear();
    } else {
        evaluateBase();
    }

    auto layered = animationCompositions_->EvaluateLayers(*this, mesh, required, AttributeModes(),
                                                          local, channels);
    if (!layered && covered.Value()) {
        evaluateBase();
    }

    return layered;
}

void SkeletalMeshComponent::EvaluateBasePose(const SkinnedMeshShared& mesh,
                                             const RequiredBones& required, Span<Transform3f> local,
                                             Span<Transform3f> component) const noexcept {
    if (HasGivenPose()) {
        givenPose_->CopyTo(required, local);
        return;
    }

    if (!hasClipBinding_) {
        const Span<const Transform3f> reference = mesh.bones.ReferenceLocal();
        for (const uint16 bone : required.Evaluate()) {
            local[bone] = reference[bone];
        }

        return;
    }

    const bool extractsRootMotion = rootMotionMode_ != rocks::RootMotionMode::None;
    if (!loadedClip_) {
#if ROCKS_WITH_EDITOR_DATA
        if (ShowsPreviewBase()) {
            previewBase_->EvaluatePose(mesh.bones, required, local, component);
            blendPlayback_->AddPose(mesh.bones, required, extractsRootMotion, local);
            return;
        }
#endif

        blendPlayback_->EvaluatePose(mesh.bones, required, extractsRootMotion, local);
        return;
    }

    const AnimationClipShared& clip = *loadedClip_;
    // None이 아니면 rootMotion.enable을 켠 클립의 root를 고정한다. 움직임을 쓰지 않는
    // AnimationCompositionsOnly에서도 고정한다(UE 단일 노드 — AnimationComposition 8.3절).
    // component 칸은 부르는 쪽이 다시 채운다.
    ClipPoseContext context;
    context.seconds = clipTime_;
    context.interpolation = clip.interpolation;
    context.rootMotion = clip.rootMotion;
    context.extractRootMotion = extractsRootMotion;
    EvaluateClipPose(mesh.bones, clipBinding_, clip.playback, required, context, local, component);
}

void SkeletalMeshComponent::EvaluateBaseCurves(CurveSet& curves) noexcept {
    curves.Clear();
    if (!allowAnimCurveEvaluation_) {
        return;
    }

    if (HasGivenPose()) {
        if (auto copied = OverrideCurves(curves, givenPose_->Channels().curves); !copied) {
            Log::Warning(LogSkeletalMeshClipPlayback,
                         "Curves given to skinned mesh {Mesh} could not be stored: {Error}",
                         GetSkinnedAsset().asset, ErrorCodeName(copied.Error()));
        }

        return;
    }

    if (!hasClipBinding_) {
        return;
    }

    if (!loadedClip_) {
        auto evaluated = blendPlayback_->EvaluateCurves(curves);
#if ROCKS_WITH_EDITOR_DATA
        if (evaluated && ShowsPreviewBase()) {
            evaluated = previewBase_->AddCurves(curves);
        }
#endif

        if (!evaluated) {
            Log::Warning(LogSkeletalMeshClipPlayback,
                         "Animation {Asset} curves could not be stored: {Error}",
                         currentClip_.asset, ErrorCodeName(evaluated.Error()));
            curves.Clear();
        }

        return;
    }

    const AnimationClipShared& clip = *loadedClip_;
    // 이름 순 묶음으로 둔다. 컴포지션과 커브 버퍼를 맞바꾸므로 용량이 모자랄 수 있다.
    if (auto reserved = curves.TryReserve(static_cast<uint32>(clipCurveValues_.Size()));
        !reserved) {
        Log::Warning(LogSkeletalMeshClipPlayback,
                     "Animation {Asset} curves could not be stored: {Error}", currentClip_.asset,
                     ErrorCodeName(reserved.Error()));
        return;
    }

    EvaluateClipCurves(clip.playback, clipTime_, clipCurveValues_.View());
    for (usize curve = 0; curve < clipCurveValues_.Size(); ++curve) {
        if (auto set = curves.TrySet(clip.playback.curves[curve].name, clipCurveValues_[curve]);
            !set) {
            Log::Warning(LogSkeletalMeshClipPlayback,
                         "Animation {Asset} curves could not be stored: {Error}",
                         currentClip_.asset, ErrorCodeName(set.Error()));
            curves.Clear();
            return;
        }
    }
}

void SkeletalMeshComponent::EvaluateBaseAttributes(const RequiredBones& required,
                                                   AnimationAttributeSet& attributes) noexcept {
    attributes.Clear();
    const AnimationAttributeBlendModeTable* const modes = AttributeModes();
    auto evaluated = Result<void>::Success();
    if (HasGivenPose()) {
        evaluated = attributes.TryAssign(givenPose_->Channels().attributes, required);
        if (evaluated && modes != nullptr) {
            modes->ApplyTo(attributes);
        } else if (evaluated) {
            // 준 쪽이 적은 방식은 쓰지 않는다.
            AnimationAttributeBlendModeTable(clipLocal_.GetAllocator()).ApplyTo(attributes);
        }
    } else if (hasClipBinding_ && loadedClip_) {
        evaluated = EvaluateClipAttributes(clipBinding_, loadedClip_->playback, required, clipTime_,
                                           attributes);
        if (evaluated && modes != nullptr) {
            modes->ApplyTo(attributes);
        }
    } else if (hasClipBinding_) {
        evaluated = blendPlayback_->EvaluateAttributes(required, modes, attributes);
#if ROCKS_WITH_EDITOR_DATA
        if (evaluated && ShowsPreviewBase()) {
            evaluated = previewBase_->AddAttributes(required, modes, attributes);
        }
#endif
    }

    if (!evaluated) {
        Log::Warning(LogSkeletalMeshClipPlayback,
                     "Animation attributes of skinned mesh {Mesh} could not be stored: {Error}",
                     GetSkinnedAsset().asset, ErrorCodeName(evaluated.Error()));
        attributes.Clear();
    }
}

void SkeletalMeshComponent::RestoreReferencePose() noexcept {
    clipLocalShown_ = false;
    StopAttributeMotion();
    CatchUpShownPose();
    ForgetInertialPose();

    // 밖에서 받은 자세는 그만둘 때 지운다.
    if (!clipPoseApplied_ || debugPose_) {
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

    poseBlended_ = false;
    OnPoseWritten();
}

} // namespace rocks
