#include <Animation/AnimationClip.generated.h>
#include <Animation/AnimationClip.h>
#include <Animation/RootMotionMode.h>
#include <AnimationRuntime/ClipPoseContext.h>
#include <AnimationRuntime/Composition/AnimationCompositionRootMotionScope.h>
#include <AnimationRuntime/Composition/AnimationCompositionRootMotionSource.h>
#include <AnimationRuntime/RootMotion.h>
#include <AnimationRuntime/RootMotionAccumulator.h>
#include <Core/Assert.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Core/ScopeExit.h>
#include <World/Actor.generated.h>
#include <World/Actor.h>
#include <World/Component.generated.h>
#include <World/Movement/RootMotionModifierContext.h>
#include <World/Movement/RootMotionMove.h>
#include <World/SceneComponent.h>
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
#include "SkeletalMeshBlendPlayback.h"
#include "SkeletalMeshGivenPose.h"
#include "SkeletalMeshGraphPlayback.h"
#include "SkeletalMeshPoseTickPlan.h"
#include "SkeletalMeshPostProcess.h"
#include "SkeletalMeshDebugPose.h"

// 애니메이션 시간의 진행과 root motion이다(Docs/Design/AnimationComposition 8.3절). 캐릭터 이동이
// 시간을 먼저 진행하면 컴포넌트의 Tick은 pose 평가와 이벤트만 이어서 한다.
namespace rocks {

namespace skeletal_mesh_root_motion {

constexpr LogCategory LogSkeletalMeshRootMotion{"WorldIntegration.SkeletalMeshRootMotion"};

AnimationCompositionRootMotionScope ScopeOf(RootMotionMode mode) noexcept {
    switch (mode) {
    case RootMotionMode::None:
    case RootMotionMode::Discard:
        return AnimationCompositionRootMotionScope::None;
    case RootMotionMode::Everything:
        return AnimationCompositionRootMotionScope::All;
    case RootMotionMode::AnimationCompositionsOnly:
        return AnimationCompositionRootMotionScope::ActiveOnly;
    }

    ROCKS_ASSERT(false);
    return AnimationCompositionRootMotionScope::None;
}

Transform WorldTransformOf(const SceneComponent& scene) noexcept {
    return Transform(scene.WorldQuaternion(), scene.WorldLocation(), scene.WorldScale3D());
}

} // namespace skeletal_mesh_root_motion

bool SkeletalMeshComponent::CanAnimate() const noexcept {
    return IsRegistered() && enableAnimation_ && !noSkeletonUpdate_ && !debugPose_ &&
           LeaderPoseComponent().IsNull();
}

bool SkeletalMeshComponent::IsPlayingRootMotion() const noexcept {
    // 받은 pose에는 움직임이 없다.
    if (!CanAnimate() || pauseAnims_ || givenPose_) {
        return false;
    }

    switch (rootMotionMode_) {
    case rocks::RootMotionMode::None:
    case rocks::RootMotionMode::Discard:
        return false;
    case rocks::RootMotionMode::Everything:
        return true;
    case rocks::RootMotionMode::AnimationCompositionsOnly:
        return IsMovedByAttribute() ||
               (animationCompositions_ && animationCompositions_->HasActiveRootMotion());
    }

    ROCKS_ASSERT(false);
    return false;
}

Span<const AnimationCompositionRootMotionSource>
SkeletalMeshComponent::RootMotionSources() const noexcept {
    return offersRootMotionSources_ ? rootMotionSources_.View()
                                    : Span<const AnimationCompositionRootMotionSource>();
}

void SkeletalMeshComponent::ShowRootMotionSources() noexcept {
    offersRootMotionSources_ = true;
    ++rootMotionSourcesSerial_;
}

void SkeletalMeshComponent::HideRootMotionSources() noexcept {
    offersRootMotionSources_ = false;
    if (!keptRootMotion_) {
        rootMotionSources_.Clear();
    }
}

void SkeletalMeshComponent::ForgetRootMotionSources() noexcept {
    offersRootMotionSources_ = false;
    rootMotionSources_.Clear();
}

Optional<Transform3f>
SkeletalMeshComponent::OfferRootMotion(const Optional<Transform3f>& motion) noexcept {
    if (!motion) {
        ForgetRootMotionSources();
        return {};
    }

    ShowRootMotionSources();
    return motion;
}

Optional<Transform3f> SkeletalMeshComponent::AdvanceRootMotion(double deltaSeconds) noexcept {
    ROCKS_ASSERT(math::IsFinite(deltaSeconds) && deltaSeconds >= 0.0);
    if (!IsPlayingRootMotion()) {
        // 처리기 안에서 부른 것이면 바깥의 진행이 목록을 정한다.
        if (!IsAdvancingAnimation()) {
            HideRootMotionSources();
        }

        return {};
    }

    if (IsAdvancingAnimation()) {
        Log::Warning(skeletal_mesh_root_motion::LogSkeletalMeshRootMotion,
                     "Root motion on skinned mesh {Mesh} was not advanced because it was requested "
                     "inside an animation event handler",
                     GetSkinnedAsset().asset);
        return {};
    }

    // 컴포넌트가 이 프레임에 먼저 Tick했다. 이동 뒤에 Tick하는 간선은 처음 움직임을 가져갈 때
    // 걸린다. 먼저 Tick한 프레임의 시간은 이미 흘렀다.
    if (HasWorld() && tickAdvancedFrame_ == GetWorld().LastStep().frameIndex) {
        const Optional<Transform3f> ticked = keptRootMotion_;
        keptRootMotion_.Reset();
        return OfferRootMotion(ticked);
    }

    // 컴포넌트의 Tick 없이 다시 불렸다. 앞 진행의 이벤트를 먼저 낸다.
    if (animationAdvance_.hasEvents) {
        SendAnimationEvents();
        if (!IsPlayingRootMotion()) {
            HideRootMotionSources();
            return {};
        }
    }

    // 갖고 있던 움직임의 항목은 이번 진행의 항목 앞에 남는다.
    HideRootMotionSources();
    const Optional<Transform3f> kept = keptRootMotion_;
    keptRootMotion_.Reset();
    // 이 진행의 그래프가 보는 시계다. 이어지는 Tick은 다시 더하지 않는다.
    tickedSeconds_ += deltaSeconds;
    AdvanceAnimation(deltaSeconds);
    // 처리기가 애니메이션을 끄거나 leader를 따르게 했어도 이 프레임의 시간은 흘렀다. 남은 이벤트는
    // 그 Tick이 낸다. 컴포넌트를 뗐으면 이어서 할 일이 없다.
    animationAdvance_.isAhead = IsRegistered();
    const Optional<Transform3f> advanced = animationAdvance_.motion;
    animationAdvance_.motion.Reset();
    if (!kept) {
        return OfferRootMotion(advanced);
    }

    if (!advanced) {
        return OfferRootMotion(kept);
    }

    RootMotionAccumulator motion;
    motion.Accumulate(*kept);
    motion.Accumulate(*advanced);
    return OfferRootMotion(motion.Transform());
}

bool SkeletalMeshComponent::IsAdvancingAnimation() const noexcept {
    return isAnimationBusy_ || clipEvents_.isDispatching ||
           (postProcess_ && postProcess_->events.isDispatching) ||
           (animationCompositions_ && animationCompositions_->IsSendingEvents());
}

bool SkeletalMeshComponent::TickAnimation(const TickContext& context) noexcept {
    if (animationCompositions_) {
        animationCompositions_->SetEventsHeld(true);
    }

    if (!animationAdvance_.isAhead) {
        tickAdvancedFrame_ = context.frameIndex;
        // 아무도 가져가지 않은 움직임은 여기서 버린다.
        keptRootMotion_.Reset();
        ForgetRootMotionSources();
        AdvanceAnimation(context.deltaSeconds);
        // 옮기는 동안 겹침 처리기가 시간을 다시 진행하지 못하게 한다.
        isAnimationBusy_ = true;
        ApplyOwnRootMotion(context.deltaSeconds);
        isAnimationBusy_ = false;
    }

    animationAdvance_.isAhead = false;
    const bool evaluatesPose = animationAdvance_.evaluatesPose;
    // 값을 읽던 그래프를 멈췄거나 바꿨다.
    if (!waitedInputs_.Components().IsEmpty() && !ReadsAnimationInputs()) {
        WaitForAnimationInputs({});
    }

    if (animationCompositions_) {
        animationCompositions_->SealPaths();
    }

    const bool updatesPose = UpdatePose(evaluatesPose);
    // step이 계산을 건너뛰어 그대로인 Tick은 pose가 확정됐다고 알리지 않는다.
    holdsPose_ = !updatesPose && !poseStep_.evaluatesPose;
    // 이벤트는 진행·평가 뒤다(UE TriggerAnimNotifies — 처리기가 이번 pose를 본다).
    SendAnimationEvents();
    return updatesPose;
}

void SkeletalMeshComponent::OnLeaderPoseChanged() noexcept {
    // leader의 pose가 밖에서 받은 자세를 이긴다.
    debugPose_.Reset();
    clipLocalShown_ = false;
    ForgetInertialPoseHistory();
    // leader도 같은 출처로 Tick을 건다. 새 leader의 것은 남기고, 끊은 뒤에는 평가할 때 다시 건다.
    AnimationTickPrerequisites kept;
    if (waitedInputs_.Contains(LeaderPoseComponent())) {
        (void)kept.Add(LeaderPoseComponent());
    }

    WaitForAnimationInputs(kept);
    waitedInputs_ = {};
    // 끊었으면 자기 pose를 다시 고친다. 걸었으면 구간 이벤트의 끝을 내야 하므로 leader와 follower를
    // 다 바꾼 뒤에 멈춘다(OnLeaderPoseSettled).
    if (LeaderPoseComponent().IsNull()) {
        RefreshPostProcess();
    }
}

void SkeletalMeshComponent::OnLeaderPoseSettled() noexcept {
    RefreshPostProcess();
}

void SkeletalMeshComponent::OnFollowerTick() noexcept {
    // leader의 pose를 쓰는 동안에는 앞서 기억한 pose를 관성 블렌드에 쓸 수 없다. 재생의 시간이
    // 흐르지 않으므로 기다리던 요청은 남긴다.
    ForgetInertialPoseHistory();

    // leader를 따르기 전에 진행한 시간의 이벤트와 통지다. pose와 움직임은 쓰지 않는다.
    animationAdvance_.isAhead = false;
    animationAdvance_.motion.Reset();
    keptRootMotion_.Reset();
    ForgetRootMotionSources();
    StopAttributeMotion();
    if (animationCompositions_) {
        animationCompositions_->SkipFollowedTime(*this);
    }

    if (animationAdvance_.hasEvents) {
        SendAnimationEvents();
    }
}

void SkeletalMeshComponent::AdvanceAnimation(double deltaSeconds) noexcept {
    ROCKS_ASSERT(!isAnimationBusy_);
    isAnimationBusy_ = true;
    ROCKS_ON_SCOPE_EXIT {
        isAnimationBusy_ = false;
    };

    // 보이지 않으면 설정에 따라 일부만 한다(8.4절). Everything은 재생이 없어도 늘 root motion을
    // 재생 중이므로 보이지 않을 때 시간을 진행할 이유로 삼지 않는다(UE
    // IsPlayingNetworkedRootMotion).
    const bool isPlaying = animationCompositions_ && !animationCompositions_->IsIdle();
    const bool isBlending = !isPlaying && HasCompositionInertia();
    const bool hasRootMotion =
        rootMotionMode_ == rocks::RootMotionMode::AnimationCompositionsOnly &&
        animationCompositions_ && animationCompositions_->HasRootMotion();
    const SkeletalMeshPoseTickPlan plan =
        PlanSkeletalMeshPoseTick(IsPoseVisible(), VisibilityBasedPoseTick(), isPlaying, isBlending,
                                 hasRootMotion, deltaSeconds > 0.0);

    SkeletalMeshAnimationAdvance advance;
    advance.hasEvents = true;
    // pose를 계산하기 전에 여러 번 진행했으면 한 번이라도 필요했던 계산을 한다.
    advance.evaluatesPose =
        plan.evaluatesPose || (animationAdvance_.isAhead && animationAdvance_.evaluatesPose);

    // UE ShouldTickPose(:1915): 일시정지면 시간만 진행하지 않는다. 진행은 UE
    // TickAnimation(DeltaTime × GlobalAnimRateScale)이다.
    const auto isCompositionMoving = [&]() noexcept {
        return animationCompositions_ && animationCompositions_->HasActiveRootMotion();
    };
    const bool wasCompositionMoving = isCompositionMoving();
    bool compositionsAdvanced = false;
    if (animationCompositions_ && CanAnimate() && !pauseAnims_ && plan.advancesCompositions) {
        compositionsAdvanced = animationCompositions_->Advance(
            *this, deltaSeconds * static_cast<double>(globalAnimRateScale_),
            skeletal_mesh_root_motion::ScopeOf(rootMotionMode_));
    } else if (animationCompositions_) {
        animationCompositions_->SkipFollowedTime(*this);
    }

    // 처리기가 상태를 바꿨을 수 있어 다시 본다.
    if (CanAnimate() && !pauseAnims_) {
        const double seconds = deltaSeconds * static_cast<double>(globalAnimRateScale_);
        if (IsAnimationGraphPlaying() && plan.advancesMainPlayback) {
            // 컴포지션을 진행했으면 그때 이미 셌다.
            secondsSincePose_ += compositionsAdvanced ? 0.0 : seconds;
            constexpr bool IsStarting = false;
            auto updated = UpdateAnimationGraph(deltaSeconds, IsStarting);
            advance.movesGraph = updated.IsOk();
            if (!updated) {
                Log::Warning(skeletal_mesh_root_motion::LogSkeletalMeshRootMotion,
                             "Animation graph {Asset} was not updated this frame: {Error}",
                             animationGraph_.asset, ErrorCodeName(updated.Error()));
            }
        } else if (singleNodeActive_ && plan.advancesMainPlayback) {
            // 재생 자료가 아직 없으면 진행하지 않는다(UE CurrentAsset 없음).
            if (AnimationLength()) {
                advance.movesClip = true;
                advance.clipSerial = clipChangeSerial_;
                advance.clipTravel = AdvanceSingleNode(seconds);
                // 컴포지션을 진행했으면 그때 이미 셌다.
                secondsSincePose_ += compositionsAdvanced ? 0.0 : seconds;
            }
        } else {
            advance.endsMainEvents = plan.endsMainEvents;
        }

        const bool movesPostProcess = plan.advancesMainPlayback && AdvancePostProcess(deltaSeconds);
        if (advance.movesGraph || advance.movesClip || movesPostProcess) {
            AddAttributeMotionTime(deltaSeconds);
        }
    }

    animationAdvance_ = advance;
    // 이번 진행에서 블렌드 아웃을 시작한 컴포지션은 그때까지의 움직임을 낸다.
    const bool compositionMoves =
        isCompositionMoving() || (compositionsAdvanced && wasCompositionMoving);
    animationAdvance_.motion = AdvanceAttributeMotion(deltaSeconds, compositionMoves);
    if (animationAdvance_.motion) {
        return; // 재생의 움직임을 대신한다
    }

    const usize earlierSources = rootMotionSources_.Size();
    // 처리기가 등록을 해제했으면 재생 자료를 더 쥐지 않는다.
    if (compositionsAdvanced && IsRegistered()) {
        animationCompositions_->CollectRootMotionSources(rootMotionSources_);
    }

    animationAdvance_.motion = CollectRootMotion(compositionsAdvanced);
    if (!animationAdvance_.motion) {
        rootMotionSources_.Truncate(earlierSources);
    }
}

void SkeletalMeshComponent::SendAnimationEvents() noexcept {
    const SkeletalMeshAnimationAdvance advance = animationAdvance_;
    animationAdvance_.hasEvents = false;
    animationAdvance_.movesClip = false;
    animationAdvance_.endsMainEvents = false;
    const bool wasBusy = isAnimationBusy_;
    isAnimationBusy_ = true;
    // 단일 클립의 처리기가 조작 함수를 불러도 컴포지션의 이벤트는 그 차례에 낸다(6.9절).
    if (animationCompositions_) {
        animationCompositions_->SetEventsHeld(true);
    }

    // suppressNotifyEventDispatch면 이 구간을 버린다(활성 구간은 그대로). 진행한 뒤에 애니메이션을
    // 껐어도 지나온 구간의 이벤트는 낸다.
    const bool sendsEvents = !suppressNotifyEventDispatch_;
    if (advance.hasEvents && IsRegistered()) {
        if (advance.movesClip) {
            // 진행한 뒤에 클립이 바뀌었으면 새 클립의 구간이 아니다.
            if (sendsEvents && advance.clipSerial == clipChangeSerial_) {
                DispatchClipEvents(advance.clipTravel,
                                   blendPlayback_ ? blendPlayback_->AdvancedSamples()
                                                  : Span<const AnimationBlendSamplePlayback>());
            }
        } else if (advance.endsMainEvents) {
            // UE UpdateAnimation(:709): 컴포지션만 진행하면 이벤트 목록을 비워 구간 이벤트가
            // 끝난다.
            if (sendsEvents) {
                EndClipEvents(true);
            }
        } else {
            SendAnimationGraphEvents(sendsEvents);
        }
    }

    // 내지 않기로 한 것은 다음 프레임에도 내지 않는다.
    if (graphPlayback_) {
        graphPlayback_->ClearEvents();
    }

    if (animationCompositions_) {
        animationCompositions_->SendEvents(*this);
    }

    // 앞의 처리기가 후처리를 껐거나 등록을 해제했으면 남은 이벤트가 없다.
    if (postProcess_ && advance.hasEvents) {
        SendPostProcessEvents(sendsEvents, advance.endsMainEvents);
    }

    isAnimationBusy_ = wasBusy;
}

Optional<Transform3f> SkeletalMeshComponent::CollectRootMotion(bool compositionsAdvanced) noexcept {
    if (givenPose_) {
        return {};
    }

    // 처리기가 방식을 바꿨으면 모은 범위와 다를 수 있지만 다음 진행부터 맞는다.
    switch (rootMotionMode_) {
    case rocks::RootMotionMode::None:
    case rocks::RootMotionMode::Discard:
        return {};
    case rocks::RootMotionMode::AnimationCompositionsOnly:
        return compositionsAdvanced ? animationCompositions_->CombinedRootMotion()
                                    : Optional<Transform3f>();
    case rocks::RootMotionMode::Everything:
        break;
    }

    if (IsAnimationGraphPlaying()) {
        return CollectGraphRootMotion(compositionsAdvanced);
    }

    // 단일 클립은 레이어가 덮고 남은 비율만 움직인다. 비율은 컴포지션이 진행한 뒤의 가중이다.
    RootMotionAccumulator motion;
    float remaining = 1.0f;
    const SkinnedMeshShared* mesh = LoadedSkinnedMesh();
    if (animationCompositions_ && mesh != nullptr) {
        // 컴포지션의 시간이 흐르지 않았으면 재생의 움직임은 앞 진행의 것이다. 비율만 쓴다.
        RootMotionAccumulator unused;
        auto blended = animationCompositions_->BlendRootMotion(
            *this, *mesh, compositionsAdvanced ? motion : unused);
        if (!blended) {
            Log::Warning(skeletal_mesh_root_motion::LogSkeletalMeshRootMotion,
                         "Root motion on skinned mesh {Mesh} was dropped this frame: {Error}",
                         GetSkinnedAsset().asset, ErrorCodeName(blended.Error()));
            return {};
        }

        remaining = blended.Value();
    }

    if (remaining > 0.0f) {
        if (const Optional<Transform3f> moved = ClipRootMotion(); moved) {
            motion.AccumulateWithBlend(*moved, remaining);
        }
    }

    if (!motion.HasRootMotion()) {
        return {};
    }

    motion.MakeUpToFullWeight();
    return motion.Transform();
}

Optional<Transform3f> SkeletalMeshComponent::ClipRootMotion() const noexcept {
    if (!animationAdvance_.movesClip || !hasClipBinding_) {
        return {};
    }

    if (!loadedClip_) {
        return blendPlayback_->RootMotion();
    }

    // 끝에 머문 클립은 움직임이 없다(8.3.1절).
    if (!loadedClip_->rootMotion.enable || !animationAdvance_.clipTravel.Moved()) {
        return {};
    }

    const AnimationClipShared& clip = *loadedClip_;
    ClipPoseContext context;
    context.interpolation = clip.interpolation;
    context.rootMotion = clip.rootMotion;
    return ExtractRootMotion(clipBinding_, clip.playback, context, animationAdvance_.clipTravel);
}

void SkeletalMeshComponent::ApplyOwnRootMotion(double deltaSeconds) noexcept {
    const Optional<Transform3f> motion = animationAdvance_.motion;
    animationAdvance_.motion.Reset();
    if (!motion || !CanApplyRootMotion()) {
        ForgetRootMotionSources();
        return;
    }

    World& world = GetWorld();
    bool consumesRootMotion = false;
    auto found = world.With<Actor>(GetOwner(), [&](const Actor& owner) noexcept {
        consumesRootMotion = owner.ConsumesRootMotion();
    });
    // Actor 하나는 목록에서 가장 앞의 컴포넌트로만 움직인다.
    if (!found || !FindRootMotionProvider(world, GetOwner(), Handle()).IsNull()) {
        ForgetRootMotionSources();
        return;
    }

    if (consumesRootMotion) {
        // 이동이 이 컴포넌트의 시간을 진행하지 않은 프레임이다. 다음 이동이 가져간다.
        keptRootMotion_ = motion;
        return;
    }

    ShowRootMotionSources();
    bool canMove = false;
    WithOwnerRoot([&](SceneComponent& root) noexcept { canMove = CanMoveOwnerRoot(root); });
    if (!canMove) {
        return; // 뽑은 양은 버린다
    }

    RootMotionModifierContext context;
    context.provider = Handle();
    context.deltaSeconds = deltaSeconds;
    const Transform3f modified = ModifyRootMotion(world, GetOwner(), context, *motion);
    // 게임의 처리기가 이 컴포넌트나 Actor를 파괴하거나 Actor의 root를 바꿨을 수 있다.
    if (!CanApplyRootMotion()) {
        return;
    }

    WithOwnerRoot([&](SceneComponent& root) noexcept {
        if (CanMoveOwnerRoot(root)) {
            MoveOwnerRoot(root, modified);
        }
    });
}

bool SkeletalMeshComponent::CanApplyRootMotion() const noexcept {
    // 파괴를 요청해도 정리할 때까지는 등록되어 있다. 그 사이에 옮기면 붙어 있던 Actor가 함께
    // 밀린다.
    return HasWorld() && IsRegistered() && GetState() != ComponentState::PendingDestroy;
}

template <class Function>
void SkeletalMeshComponent::WithOwnerRoot(Function&& function) noexcept {
    World& world = GetWorld();
    ObjectHandle root;
    (void)world.With<Actor>(GetOwner(),
                            [&](const Actor& owner) noexcept { root = owner.RootComponent(); });
    if (root == Handle()) {
        function(*this);
        return;
    }

    (void)world.With<SceneComponent>(root, function);
}

bool SkeletalMeshComponent::CanMoveOwnerRoot(const SceneComponent& root) noexcept {
    if (root.IsMovedByServer()) {
        return false; // 서버의 애니메이션이 옮긴 자리가 온다
    }

    if (root.Mobility() != ComponentMobility::Movable) {
        if (!rootMotionBlockedReported_) {
            rootMotionBlockedReported_ = true;
            Log::Warning(
                skeletal_mesh_root_motion::LogSkeletalMeshRootMotion,
                "Root motion on skinned mesh {Mesh} cannot move its actor because the root "
                "component is not movable",
                GetSkinnedAsset().asset);
        }

        return false;
    }

    // 시뮬레이션 중이면 물리가 움직인다.
    bool isSimulating = false;
    (void)GetWorld().With<PrimitiveComponent>(root.Handle(),
                                              [&](const PrimitiveComponent& primitive) noexcept {
                                                  isSimulating = primitive.IsSimulatingPhysics();
                                              });
    return !isSimulating;
}

void SkeletalMeshComponent::MoveOwnerRoot(SceneComponent& root,
                                          const Transform3f& motion) noexcept {
    const RootMotionMove move =
        ConvertRootMotionToWorld(skeletal_mesh_root_motion::WorldTransformOf(*this),
                                 skeletal_mesh_root_motion::WorldTransformOf(root), motion);
    const Quatd rotation = move.rotation * root.WorldQuaternion();
    World& world = GetWorld();
    // Primitive는 겹침과 body까지 맞추는 MoveComponent로 옮긴다.
    auto moved = world.With<PrimitiveComponent>(
        root.Handle(), [&](PrimitiveComponent& primitive) noexcept -> Result<void> {
            auto placed = primitive.MoveComponent(move.translation, rotation, false, nullptr, {});
            return placed ? Result<void>::Success() : Result<void>::Failure(placed.Error());
        });
    if (!moved && moved.Error() == ErrorCode::TypeMismatch) {
        moved = root.SetWorldLocationAndRotation(root.WorldLocation() + move.translation, rotation);
    }

    if (!moved) {
        Log::Warning(skeletal_mesh_root_motion::LogSkeletalMeshRootMotion,
                     "Root motion on skinned mesh {Mesh} could not move its actor: {Error}",
                     GetSkinnedAsset().asset, ErrorCodeName(moved.Error()));
    }
}

} // namespace rocks
