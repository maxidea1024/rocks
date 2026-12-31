#include <AnimationRuntime/ClipBindingWarning.h>
#include <Base/Compiler.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Meta/GeneratedType.h>
#include <World/Component.generated.h>
#include <World/Primitives/PrimitiveComponent.generated.h>
#include <World/SceneComponent.generated.h>
#include <World/World.h>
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
#include "SkeletalMeshAnimationSource.h"
#include "SkeletalMeshBlendPlayback.h"
#include "SkeletalMeshGivenPose.h"
#include "SkeletalMeshGraphPlayback.h"
#include "SkeletalMeshPostProcess.h"
#include "SkeletalMeshPreviewBase.h"

namespace rocks {

namespace {

constexpr LogCategory LogSkeletalMeshSingleNode{"WorldIntegration.SkeletalMeshSingleNode"};

} // namespace

void SkeletalMeshComponent::SetAnimationMode(rocks::AnimationMode mode) noexcept {
    if (!enableAnimation_) {
        Log::Warning(LogSkeletalMeshSingleNode,
                     "SetAnimationMode: animation is disabled on skinned mesh {Mesh}",
                     GetSkinnedAsset().asset);
        return;
    }

    if (animationMode_ == mode) {
        return;
    }

    ChangeFieldNow(EditEffect::Rebuild, &SkeletalMeshComponent::AssignAnimationMode, mode);
    RefreshMainPlayback();
}

void SkeletalMeshComponent::SetEnableAnimation(bool value) noexcept {
    if (enableAnimation_ == value) {
        return;
    }

    ChangeFieldNow(EditEffect::Rebuild, &SkeletalMeshComponent::AssignEnableAnimation, value);
    RefreshMainPlayback();
    // 꺼진 동안 편집한 시작 값을 지금 맞춘다.
    ApplyEditedStartValues();
}

void SkeletalMeshComponent::RefreshMainPlayback() noexcept {
    if (!IsAnimationGraphPlaying() && !IsPostProcessPlaying()) {
        // 아래의 시작이 저장 값을 읽는다. 뒤에서 또 시작하지 않게 먼저 끝낸다.
        ApplyEditedGraphStartValues();
    }

    // 구간 이벤트의 추적기를 두 방식이 함께 쓰므로 앞의 것을 끝낸 뒤 새것을 시작한다.
    const auto playsGraph = [&]() noexcept { return IsRegistered() && PlaysAsGraph(); };
    if (holdsGraph_ && !playsGraph()) {
        CloseAnimationGraph(true);
        ShowRemainingPose();
    } else if (graphPlayback_ && !PlaysAsGraph()) {
        // 등록하기 전에 방식을 바꿨거나, 재생하지 않던 그래프 대신 받은 pose를 쓴다.
        graphPlayback_->ForgetTransitionRequests();
    }

    RefreshSingleNode();
    if (playsGraph()) {
        OpenAnimationGraph();
    }

    // 주 그래프가 후처리 그래프와 같아졌거나 달라졌을 수 있다.
    RefreshPostProcess();
}

Result<void> SkeletalMeshComponent::OnRegister() noexcept {
    if (auto registered = SkinnedMeshComponent::OnRegister(); !registered) {
        return registered;
    }

    // 아래의 시작이 저장 값을 읽는다. 등록 전에는 재생하는 그래프가 없다.
    ApplyEditedGraphStartValues();
#if ROCKS_WITH_EDITOR_DATA
    RequestPreviewBaseLoad();
#endif
    if (WantsSingleNode() && !singleNodeActive_) {
        StartSingleNode();
    }

    if (PlaysAsGraph()) {
        OpenAnimationGraph();
    }

    constexpr bool IsRegistering = true;
    RefreshPostProcess(IsRegistering);

    // physics asset body override를 요청한다(9.9.12절 PH9e13b — 물리 상태 만들기 전).
    SyncBodyOverrides(IsRegistering);
    // 천 시작 항목의 선행(같은 Component 주 Tick)과 앞 루트 본 행렬이다(13.3.3절·13.3.11절).
    RegisterClothTickPrerequisite();
    clothRecreateWaits_ = false;
    prevRootBoneMatrix_ = RootBoneWorldMatrix();
    // 천 인스턴스를 만든다(UE SMC:1073–1074 — 13.3.11절).
    RecreateClothingActorsForLifetime();
    return Result<void>::Success();
}

void SkeletalMeshComponent::OnUnregister() noexcept {
    // UE OnUnregister → UninitializeAnimation(AnimInstance.cpp:481–503): 활성 구간마다 끝을 낸다.
    // World 철거 중(TearingDown·Destroyed)에는 처리기를 부르지 않고 비운다(Rocks).
    const bool tearingDown = !HasWorld() || GetWorld().State() == WorldState::TearingDown ||
                             GetWorld().State() == WorldState::Destroyed;
    // 다시 등록하면 설정한 재생을 한다. 주는 쪽은 자리가 비었는지 보고 다시 잡는다.
    if (givenPose_) {
        givenPose_.Reset();
        clipChannels_.Clear();
        RestoreReferencePose();
    }

    if (singleNodeActive_) {
        // 곧 메시까지 놓으므로 컴포지션을 다시 평가하지 않는다.
        StopSingleNode(!tearingDown, false);
    }

    if (holdsGraph_) {
        CloseAnimationGraph(!tearingDown);
        clipChannels_.Clear();
        RestoreReferencePose();
    }

    if (postProcess_ && !postProcess_->held.IsNull()) {
        ClosePostProcess(!tearingDown);
        clipChannels_.Clear();
        RestoreReferencePose();
    }

#if ROCKS_WITH_EDITOR_DATA
    ReleasePreviewBaseLoad();
#endif
    if (!tearingDown) {
        WaitForAnimationInputs({});
    }

    ForgetInertialPose();
    if (animationCompositions_) {
        animationCompositions_->Reset(*this, tearingDown);
        animationCompositions_->ReleaseEntries(*this);
    }

    // 이동이 앞서 진행한 시간과 갖고 있던 움직임은 다시 등록한 뒤에 쓰지 않는다.
    animationAdvance_ = SkeletalMeshAnimationAdvance{};
    keptRootMotion_.Reset();
    ForgetRootMotionSources();
    StopAttributeMotion();
    tickAdvancedFrame_ = NoTickFrame;

    ReleaseBodyOverrides();
    // 천 인스턴스는 기반 해제 전에 지운다(UE SMC:1105–1106).
    ReleaseAllClothingResources();
    SkinnedMeshComponent::OnUnregister();
}

void SkeletalMeshComponent::OnSkinnedMeshChanged() noexcept {
    // 옛 메시에 연결된 재생을 먼저 끝낸다. 아래의 pose 평가가 새 메시로 돈다.
    if (animationCompositions_) {
        animationCompositions_->OnMeshChanged();
    }

    // 자료는 쥐고 있다가 OnSkinnedMeshSettled가 구간 이벤트의 끝을 낸다.
    if (graphPlayback_) {
        graphPlayback_->Stop();
    }

    StopPostProcess();
    if (givenPose_) {
        givenPose_->Drop();
    }

    // 앞 메시의 pose와 커브는 새 메시에 맞지 않는다.
    ForgetInertialPose();
    StopAttributeMotion();
    clipLocalShown_ = false;
    clipChannels_.Clear();
#if ROCKS_WITH_EDITOR_DATA
    BindPreviewBase();
#endif
    RebuildClipBinding();
    // 클립이 있으면 위에서 평가했다. 물리 body와 천은 옮긴 자세에서 만든다.
    if (!hasClipBinding_ && HasPreviewPose() && enableAnimation_ && !noSkeletonUpdate_ &&
        !useRefPoseOnInitAnim_ && LeaderPoseComponent().IsNull()) {
        EvaluateAnimationPose();
    }

    // per-poly 대체 재질(슬롯 0)이 새 메시 값을 따른다(곧 물리 상태를 다시 만든다 — PhysicsModule
    // 9.9.1절 PH9e2b2). 새 메시의 원천 없음은 다시 알린다(이유가 다를 수 있다).
    UpdateBodyMaterialValue();
    perPolyUnavailableReported_ = false;
    // 메시 physics asset이 바뀌었을 수 있다(body override 요청 — 9.9.12절 PH9e13b).
    SyncBodyOverrides();
    // 천은 새 사본으로 다시 만든다(UE SetSkeletalMesh — 13.3.11절). 옛 인스턴스는 옛 사본을 들고
    // 있어 사본 교체 뒤에 지워도 된다(13.3.5절). 등록 전이면 등록이 만든다.
    if (IsRegistered()) {
        RecreateClothingActorsForLifetime();
    } else {
        ReleaseAllClothingResources();
    }
}

bool SkeletalMeshComponent::WantsSingleNode() const noexcept {
    return enableAnimation_ && PlaysAsSingleNode();
}

void SkeletalMeshComponent::RefreshSingleNode() noexcept {
    // 해제·다른 모드면 끝낸다. enableAnimation을 끄는 것은 끝내지 않는다(상태 유지 — UE
    // SetEnableAnimation은 표지만 내리고, 다시 켜면 InitAnim(false)가 지금 클립·시간을 옮긴다).
    if (!IsRegistered() || !PlaysAsSingleNode()) {
        if (singleNodeActive_) {
            // Ended 처리기가 모드를 단일 노드로 되돌렸으면(그때는 아직 활성이라 무동작) 다시
            // 시작한다.
            RestartSingleNode();
        }

        return;
    }

    if (WantsSingleNode() && !singleNodeActive_) {
        StartSingleNode();
    }
}

void SkeletalMeshComponent::OnSkinnedAssetReferenceChanged() noexcept {
    // UE SetSkeletalMesh(다른 메시): ClearMorphTargets(:3568) 뒤 InitAnim(true)(:3574–3577) —
    // 새 single node instance가 저장 값(AnimationData.Initialize)으로 다시 시작한다.
    // 애니메이션이 꺼져 있으면 instance를 유지한다(UE는 bEnableAnimation일 때만 InitAnim(true) —
    // :3574–3583). 바뀐 메시 사본이 오면 binding만 다시 만든다.
    ClearMorphTargets();
    // 메시의 후처리 그래프에 준 값은 그 메시의 것이다. 새 메시의 그래프가 같아도 버린다. 아래의
    // 처리기가 새 메시에 주는 값은 남긴다.
    if (postProcessGraph_.IsNull()) {
        ForgetPostProcessValues();
    }

    if (singleNodeActive_ && enableAnimation_) {
        RestartSingleNode();
    }

    EndStoppedGraphEvents();
    ForgetInertialPose();
    // UE는 메시를 바꾸면 애니메이션 인스턴스를 새로 만들며 AnimMontage를 끝낸다.
    if (animationCompositions_) {
        animationCompositions_->Reset(*this, false);
    }

    EndStoppedPostProcessEvents();
    RefreshPostProcess();
}

void SkeletalMeshComponent::RestartSingleNode() noexcept {
    StopSingleNode(true);
    if (IsRegistered() && WantsSingleNode() && !singleNodeActive_) {
        StartSingleNode();
    }
}

void SkeletalMeshComponent::OnAnimationFieldAssigned() noexcept {
    MarkRenderStateDirtyIfPresent();
    DeferEditEffect(EditEffect::Rebuild);
}

void SkeletalMeshComponent::OnStartValueAssigned() noexcept {
    if (DeferEditEffect(EditEffect::Rebuild)) {
        startValuesWait_ = true;
    }
}

void SkeletalMeshComponent::OnInitialPositionAssigned() noexcept {
    if (DeferEditEffect(EditEffect::Rebuild)) {
        initialPositionWaits_ = true;
    }
}

void SkeletalMeshComponent::OnAnimationGraphAssigned() noexcept {
    // 쥐고 쓰는 API는 그래프를 직접 버리므로 표지를 남기지 않는다.
    const bool deferred = DeferEditEffect(EditEffect::Rebuild);
    if (holdsGraph_) {
        graphEditWaits_ = graphEditWaits_ || deferred;
        // 미룬 효과 전에 끝난 옛 로드가 새 참조에 들어오지 않게 한다.
        ReleaseGraphLoad();
    } else {
        // 재생하던 것이 없으면 지금 버린다. 뒤에 주는 값은 새 그래프의 것이다.
        DropAnimationGraph();
    }

    MarkRenderStateDirtyIfPresent();
}

void SkeletalMeshComponent::OnGraphStartValueAssigned() noexcept {
    if (DeferEditEffect(EditEffect::Rebuild)) {
        graphStartValuesWait_ = true;
    }
}

void SkeletalMeshComponent::OnPostProcessFieldAssigned() noexcept {
    MarkRenderStateDirtyIfPresent();
    DeferEditEffect(EditEffect::Rebuild);
}

void SkeletalMeshComponent::OnClothFieldAssigned() noexcept {
    if (DeferEditEffect(EditEffect::Rebuild)) {
        clothRecreateWaits_ = true;
    }
}

void SkeletalMeshComponent::ApplyEditEffects(uint16 effects) noexcept {
    if ((effects & EditEffectBit(EditEffect::Rebuild)) == 0) {
        SkinnedMeshComponent::ApplyEditEffects(effects);
        return;
    }

    // 다시 만드는 body가 per-poly 대체 재질을 쓰게 먼저 정한다.
    UpdateBodyMaterialValue();
    SkinnedMeshComponent::ApplyEditEffects(effects);
    const bool changesGraph = graphEditWaits_;
    if (changesGraph) {
        DropAnimationGraph();
    }

    RefreshMainPlayback();
    if (changesGraph) {
        ShowPoseWithoutGraph();
    }

    ApplyEditedStartValues();
    if (clothRecreateWaits_) {
        clothRecreateWaits_ = false;
        if (IsRegistered()) {
            RecreateClothingActorsForLifetime();
        }
    }
}

void SkeletalMeshComponent::ApplyEditedStartValues() noexcept {
    ApplyEditedGraphStartValues();
    ApplyEditedSingleNodeValues();
}

void SkeletalMeshComponent::ApplyEditedGraphStartValues() noexcept {
    if (!graphStartValuesWait_) {
        return;
    }

    if (!enableAnimation_ && (IsAnimationGraphPlaying() || IsPostProcessPlaying())) {
        // 멈춘 그래프는 다시 켤 때 맞춘다.
        return;
    }

    graphStartValuesWait_ = false;
    if (graphPlayback_) {
        graphPlayback_->OnInitialParametersChanged();
    }

    if (IsAnimationGraphPlaying()) {
        graphPlayback_->Stop();
        EndStoppedGraphEvents();
        StartAnimationGraph();
    }

    if (postProcess_) {
        postProcess_->playback.OnInitialParametersChanged();
    }

    if (IsPostProcessPlaying()) {
        StopPostProcess();
        StartPostProcess();
    }
}

void SkeletalMeshComponent::ApplyEditedSingleNodeValues() noexcept {
    if (!singleNodeActive_) {
        // 다음 시작이 저장 값을 읽는다.
        startValuesWait_ = false;
        initialPositionWaits_ = false;
        return;
    }

    if (!enableAnimation_) {
        // 멈춘 단일 노드는 다시 켤 때 맞춘다.
        return;
    }

    if (startValuesWait_) {
        // UE는 편집마다 컴포넌트를 다시 등록하고 InitAnim(true)가 저장 값으로 다시 시작한다. 에셋이
        // 그대로면 이미 읽은 사본을 바로 붙인다(로드를 기다리는 동안 참조 pose를 보이지 않게).
        SkeletalMeshAnimationSource kept;
        if (currentClip_ == animationToPlay_) {
            kept = AnimationSource();
        }

        RestartSingleNode();
        if (!kept.IsEmpty() && singleNodeActive_ && AnimationSource().IsEmpty() &&
            currentClip_ == animationToPlay_) {
            auto applied = kept.clip ? ApplyLoadedClip(currentClip_.asset, kept.clip)
                                     : ApplyLoadedAnimationBlend(currentClip_.asset, kept.blend);
            if (!applied) {
                Log::Warning(LogSkeletalMeshSingleNode,
                             "Animation {Asset} could not restart with its loaded copy: {Error}",
                             currentClip_.asset, ErrorCodeName(applied.Error()));
            }
        }

        return;
    }

    if (initialPositionWaits_) {
        // UE PostEditChangeProperty의 SetPosition(SavedPosition, false)이다(:1601).
        initialPositionWaits_ = false;
        clipTime_ = initialPosition_;
        ClampClipTime();
        if (LoadedAnimationBlend() != nullptr) {
            blendPlayback_->SetPosition(clipTime_);
        }

        if (LeaderPoseComponent().IsNull()) {
            EvaluateAnimationPose();
        }
    }
}

#if ROCKS_WITH_EDITOR_DATA
Result<void> SkeletalMeshComponent::SettleEditedField(Guid field) noexcept {
    using Type = GeneratedType<SkeletalMeshComponent>;
    if (field == Type::NotifyId<&SkeletalMeshComponent::initialPosition_>()) {
        // UE FSingleAnimationPlayData::ValidatePosition: [0, 길이]다. 길이를 아직 모르면 붙을 때
        // 실행 위치를 자른다.
        float limit = math::Max(initialPosition_, 0.0f);
        if (animationToPlay_.IsNull()) {
            limit = 0.0f;
        } else if (currentClip_ == animationToPlay_) {
            limit = AnimationLength().ValueOr(limit);
        }

        return AssignInitialPosition(math::Clamp(initialPosition_, 0.0f, limit));
    }

    if (field == Type::NotifyId<&SkeletalMeshComponent::postProcessMaxLod_>()) {
        return AssignPostProcessMaxLod(math::Max(postProcessMaxLod_, int32{-1}));
    }

    if (field == Type::NotifyId<&SkeletalMeshComponent::globalAnimRateScale_>()) {
        return AssignGlobalAnimRateScale(math::Max(globalAnimRateScale_, 0.0f));
    }

    if (field == Type::NotifyId<&SkeletalMeshComponent::clothVelocityScale_>()) {
        return AssignClothVelocityScale(math::Clamp(clothVelocityScale_, 0.0f, 1.0f));
    }

    if (field == Type::NotifyId<&SkeletalMeshComponent::clothGeometryScale_>()) {
        return AssignClothGeometryScale(math::Clamp(clothGeometryScale_, 0.0f, MaxClothScale));
    }

    return SkinnedMeshComponent::SettleEditedField(field);
}
#endif

void SkeletalMeshComponent::StartSingleNode() noexcept {
    singleNodeActive_ = true;
    // 저장 값으로 시작하므로 편집한 시작 값도 함께 들어간다.
    startValuesWait_ = false;
    initialPositionWaits_ = false;
    // UE FSingleAnimationPlayData::Initialize: SetAnimationAsset(AnimToPlay)(위치 0) 뒤
    // SetPosition(SavedPosition, 이벤트 없음)·SetPlayRate·SetPlaying·SetLooping.
    clipTime_ = initialPosition_;
    clipPlayRate_ = initialPlayRate_;
    clipPlaying_ = initialPlaying_;
    clipLooping_ = initialLooping_;
    blendInput_ = initialBlendInput_;
    ResetBlendClock();
    ++clipChangeSerial_;
    if (auto assigned = currentClip_.TryAssign(animationToPlay_); !assigned) {
        Log::Warning(LogSkeletalMeshSingleNode,
                     "Animation {Asset} could not be selected for single-node playback: {Error}",
                     animationToPlay_.asset, ErrorCodeName(assigned.Error()));
        return;
    }

    RequestClipLoad();
}

void SkeletalMeshComponent::StopSingleNode(bool broadcastEnded, bool keepsCompositions) noexcept {
    // UE ClearAnimScriptInstance → UninitializeAnimation → EndNotifyStates(사본을 놓기 전). 끝나는
    // 인스턴스에 Ended 처리기가 한 변경(클립 바꿈)은 이어서 버린다.
    const uint32 serial = clipChangeSerial_;
    EndClipEvents(broadcastEnded);
    if (serial != clipChangeSerial_) {
        Log::Warning(LogSkeletalMeshSingleNode,
                     "Clip changes made by event handlers while single-node playback stops on "
                     "skinned mesh {Mesh} are discarded",
                     GetSkinnedAsset().asset);
    }

    ++clipChangeSerial_;
    singleNodeActive_ = false;
    ReleaseClipLoad();
    ReleaseLoadedAnimation();
    clipTime_ = 0.0f;
    clipPlaying_ = false;
    blendInput_ = Vec2();
    ResetBlendClock();
    // 빈 경로라 할당하지 않아 실패하지 않는다.
    (void)currentClip_.TryAssign(AssetId{}, StringView{});
    if (keepsCompositions) {
        ShowRemainingPose();
        return;
    }

    clipChannels_.Clear();
    RestoreReferencePose();
}

void SkeletalMeshComponent::ShowRemainingPose() noexcept {
    // 방금 자리를 잡은 쪽이 곧 pose를 준다. 그 사이에 참조 pose를 보이지 않는다.
    if (givenPose_ && !givenPose_->HasPose()) {
        return;
    }

    // 편집 미리 보기가 옮긴 본도 참조 pose 위에 이어진다.
    if ((NeedsPoseEvaluation() || HasPreviewPose()) && enableAnimation_ && !noSkeletonUpdate_ &&
        LeaderPoseComponent().IsNull()) {
        EvaluateAnimationPose();
        return;
    }

    clipChannels_.Clear();
    RestoreReferencePose();
}

void SkeletalMeshComponent::RebuildClipBinding() noexcept {
    hasClipBinding_ = false;
    clipRequiredLod_ = NoClipRequiredLod;
    const SkinnedMeshShared* mesh = LoadedSkinnedMesh();
    const SkeletalMeshAnimationSource source = AnimationSource();
    // 그래프의 연결은 그래프 재생이 갖는다.
    if (mesh == nullptr || (!source.clip && !source.blend)) {
        return;
    }

    hasClipBinding_ = source.clip ? BindLoadedClip(*mesh) : BindLoadedBlend(*mesh);
    // UE InitAnim(:1199–1219): bTickAnimationOnSkeletalMeshInit(기본 참)이면 바로 진행 0으로
    // 평가한다. useRefPoseOnInitAnim이면 참조 pose로 두고 다음 Tick부터 평가한다.
    if (hasClipBinding_ && singleNodeActive_ && enableAnimation_ && !useRefPoseOnInitAnim_ &&
        LeaderPoseComponent().IsNull()) {
        EvaluateAnimationPose();
    }
}

bool SkeletalMeshComponent::MatchesMeshSkeleton(const SkinnedMeshShared& mesh,
                                                AssetId skeleton) const noexcept {
    if (!skeleton.IsNull() && skeleton == mesh.skeleton) {
        return true;
    }

    Log::Warning(LogSkeletalMeshSingleNode,
                 "Animation {Asset} skeleton does not match skinned mesh {Mesh} skeleton; it is "
                 "not played",
                 currentClip_.asset, GetSkinnedAsset().asset);
    return false;
}

bool SkeletalMeshComponent::BindLoadedClip(const SkinnedMeshShared& mesh) noexcept {
    const AnimationClipShared& clip = *loadedClip_;
    if (clip.additiveType != AdditiveType::None) {
        // UE SetAnimationAsset Warning — cooked 단일 노드는 가산 클립을 참조 pose로 둔다.
        Log::Warning(LogSkeletalMeshSingleNode,
                     "Animation {Asset} is additive; single-node playback shows the reference pose",
                     currentClip_.asset);
        return false;
    }

    if (!MatchesMeshSkeleton(mesh, clip.skeleton)) {
        return false;
    }

    auto built =
        BuildClipBinding(mesh.bones, clip.skeletonReference.View(), clip.retargetSources.View(),
                         clip.playback, clip.retargetSource, clipBinding_, clipBindingReport_);
    if (!built) {
        Log::Warning(LogSkeletalMeshSingleNode,
                     "Animation {Asset} could not be bound to skinned mesh {Mesh}: {Error}",
                     currentClip_.asset, GetSkinnedAsset().asset, ErrorCodeName(built.Error()));
        return false;
    }

    for (const ClipBindingWarning& warning : clipBindingReport_.warnings) {
        Log::Warning(LogSkeletalMeshSingleNode,
                     "Animation {Asset} binding: {Warning} (bone {Bone})", currentClip_.asset,
                     ClipBindingWarningName(warning.kind), warning.index);
    }

    // 커브 값 칸과 커브 묶음 용량을 미리 잡는다(프레임마다 할당하지 않게). pose 버퍼는 평가할 때
    // 메시에 맞춘다(EnsureClipRequiredBones).
    clipCurveValues_.Clear();
    if (!clipCurveValues_.TryResize(clip.playback.curves.Size()) ||
        !clipChannels_.curves.TryReserve(static_cast<uint32>(clip.playback.curves.Size()))) {
        Log::Warning(LogSkeletalMeshSingleNode,
                     "Animation {Asset} evaluation buffers could not be allocated",
                     currentClip_.asset);
        return false;
    }

    return true;
}

} // namespace rocks
