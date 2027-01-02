#include "SkeletalMeshAnimationCompositions.h"

#include <Animation/AnimationClip.generated.h>
#include <Animation/AnimationClip.h>
#include <AnimationRuntime/ClipEventFilterContext.h>
#include <Core/Assert.h>
#include <Core/Diagnostics/Log.h>
#include <World/Component.generated.h>
#include <World/Primitives/PrimitiveComponent.generated.h>
#include <World/SceneComponent.generated.h>
#include <World/World.h>
#include <WorldIntegration/Components/AnimationCompositionChange.generated.h>
#include <WorldIntegration/Components/AnimationCompositionChange.h>
#include <WorldIntegration/Components/AnimationCompositionChangeKind.generated.h>
#include <WorldIntegration/Components/AnimationCompositionNotStartedReason.generated.h>
#include <WorldIntegration/Components/AnimationMode.generated.h>
#include <WorldIntegration/Components/ClipEventPhase.generated.h>
#include <WorldIntegration/Components/KinematicBonesUpdateToPhysics.generated.h>
#include <WorldIntegration/Components/MeshComponent.generated.h>
#include <WorldIntegration/Components/PhysicsTransformUpdateMode.generated.h>
#include <WorldIntegration/Components/SkeletalMeshClipEvent.generated.h>
#include <WorldIntegration/Components/SkeletalMeshComponent.generated.h>
#include <WorldIntegration/Components/SkeletalMeshComponent.h>
#include <WorldIntegration/Components/SkinCacheUsage.generated.h>
#include <WorldIntegration/Components/SkinnedMeshComponent.generated.h>
#include <WorldIntegration/Components/VisibilityBasedPoseTick.generated.h>

// 컴포지션 재생의 시간 진행과 이벤트·통지 부르기다(Docs/Design/AnimationComposition 6.6, 6.7,
// 6.9절).
namespace rocks {

namespace skeletal_mesh_animation_compositions {

constexpr LogCategory LogSkeletalMeshAnimationCompositionEvents{
    "WorldIntegration.SkeletalMeshAnimationCompositionEvents"};

// 한 번에 내는 통지의 한도다(6.9절). SectionChanged 처리기가 늘 섹션을 옮기면 끝나지 않는다.
constexpr uint32 MaxNoticesPerDrain = 1024;

ClipEventPhase ClipPhase(AnimationCompositionEventPhase phase) noexcept {
    switch (phase) {
    case AnimationCompositionEventPhase::Triggered:
        return ClipEventPhase::Triggered;
    case AnimationCompositionEventPhase::Ended:
        return ClipEventPhase::Ended;
    case AnimationCompositionEventPhase::Began:
        return ClipEventPhase::Began;
    case AnimationCompositionEventPhase::Ticked:
        return ClipEventPhase::Ticked;
    }

    ROCKS_ASSERT(false);
    return ClipEventPhase::Triggered;
}

AnimationCompositionChangeKind ChangeKind(AnimationCompositionNoticeKind kind) noexcept {
    switch (kind) {
    case AnimationCompositionNoticeKind::BlendingOut:
        return AnimationCompositionChangeKind::BlendingOut;
    case AnimationCompositionNoticeKind::BlendedIn:
        return AnimationCompositionChangeKind::BlendedIn;
    case AnimationCompositionNoticeKind::SectionChanged:
        return AnimationCompositionChangeKind::SectionChanged;
    case AnimationCompositionNoticeKind::Ended:
        return AnimationCompositionChangeKind::Ended;
    }

    ROCKS_ASSERT(false);
    return AnimationCompositionChangeKind::Ended;
}

} // namespace skeletal_mesh_animation_compositions

bool SkeletalMeshAnimationCompositions::Advance(
    SkeletalMeshComponent& owner, double delta,
    AnimationCompositionRootMotionScope scope) noexcept {
    // 앞 진행이나 통지 한도에 걸려 남은 것을 먼저 낸다(6.9절). 재생기는 다음 프레임에 이벤트를
    // 버린다.
    const bool wasHeld = eventsHeld_;
    eventsHeld_ = false;
    Drain(owner);
    // 즉시 이벤트의 처리기가 조작 함수를 불러도 프레임을 마칠 때까지 내지 않는다.
    eventsHeld_ = true;
    const bool advanced = AdvanceFrame(owner, delta, scope);
    eventsHeld_ = wasHeld;
    return advanced;
}

bool SkeletalMeshAnimationCompositions::AdvanceFrame(
    SkeletalMeshComponent& owner, double delta,
    AnimationCompositionRootMotionScope scope) noexcept {
    TakeLeaderPaths(owner);
    if (auto begun = player_.BeginFrame(delta, scope); !begun) {
        Log::Warning(
            skeletal_mesh_animation_compositions::LogSkeletalMeshAnimationCompositionEvents,
            "Animation compositions on skinned mesh {Mesh} did not advance this frame: {Error}",
            owner.GetSkinnedAsset().asset, ErrorCodeName(begun.Error()));
        return false;
    }

    owner.secondsSincePose_ += delta;
    AnimationCompositionEvent event;
    while (player_.NextImmediateEvent(event)) {
        Fire(owner, event);
    }

    ClipEventFilterContext filter;
    filter.predictedLod = owner.PredictedLod();
    filter.dedicatedServer = owner.IsOnDedicatedServer();
    if (auto ended = player_.EndFrame(filter, random_); !ended) {
        Log::Warning(
            skeletal_mesh_animation_compositions::LogSkeletalMeshAnimationCompositionEvents,
            "Animation compositions on skinned mesh {Mesh} dropped events or root motion this "
            "frame: {Error}",
            owner.GetSkinnedAsset().asset, ErrorCodeName(ended.Error()));
    }

    return true;
}

void SkeletalMeshAnimationCompositions::SendEvents(SkeletalMeshComponent& owner) noexcept {
    eventsHeld_ = false;
    Drain(owner);
}

void SkeletalMeshAnimationCompositions::Drain(SkeletalMeshComponent& owner) noexcept {
    if (!eventsHeld_ && !draining_) {
        DrainNow(owner);
    }
}

void SkeletalMeshAnimationCompositions::DrainNow(SkeletalMeshComponent& owner) noexcept {
    const bool wasDraining = draining_;
    draining_ = true;
    uint32 notices = 0;
    while (true) {
        // 끝나는 재생의 구간 이벤트가 그 재생의 Ended보다 먼저다.
        AnimationCompositionEvent event;
        if (player_.NextImmediateEvent(event) || player_.NextEvent(event)) {
            Fire(owner, event);
            continue;
        }

        if (notices == skeletal_mesh_animation_compositions::MaxNoticesPerDrain) {
            Log::Error(
                skeletal_mesh_animation_compositions::LogSkeletalMeshAnimationCompositionEvents,
                "Animation composition handlers on skinned mesh {Mesh} caused {Limit} notices at "
                "once; any remaining notices are sent next frame",
                owner.GetSkinnedAsset().asset, notices);
            break;
        }

        AnimationCompositionNotice notice;
        if (player_.NextNotice(notice)) {
            ++notices;
            endedSeen_ = endedSeen_ || notice.kind == AnimationCompositionNoticeKind::Ended;
            Notify(owner, notice);
            continue;
        }

        const bool allEnded = endedSeen_ && player_.IsIdle();
        endedSeen_ = false;
        if (!allEnded) {
            break;
        }

        if (CanCall(owner, false)) {
            World& world = owner.GetWorld();
            const EventContext context{world.Objects(), world.Access(), owner.Handle()};
            owner.allAnimationCompositionsEnded.Broadcast(
                context, WeakObjectRef<SkeletalMeshComponent>(owner.Handle()));
        }
    }

    draining_ = wasDraining;
}

bool SkeletalMeshAnimationCompositions::CanCall(SkeletalMeshComponent& owner,
                                                bool isFinal) const noexcept {
    if (silent_ || !owner.HasWorld()) {
        return false;
    }

    auto state = owner.GetWorld().GetComponentState(owner.Handle());
    return state && (isFinal || state.Value() != ComponentState::PendingDestroy);
}

void SkeletalMeshAnimationCompositions::Fire(SkeletalMeshComponent& owner,
                                             const AnimationCompositionEvent& event) noexcept {
    if (owner.SuppressesNotifyEventDispatch() ||
        !CanCall(owner, event.phase == AnimationCompositionEventPhase::Ended)) {
        return;
    }

    SkeletalMeshClipEvent value;
    value.phase = skeletal_mesh_animation_compositions::ClipPhase(event.phase);
    value.name = event.event->name;
    value.type = event.event->type;
    value.time = event.event->time;
    value.duration = event.event->duration;
    value.instanceId = event.instanceId;
    value.reachedEnd = event.reachedEnd;
    value.immediate = event.immediate;
    value.composition = event.handle;
    value.settings = event.event->settings.IsEmpty() ? nullptr : &event.event->settings;
    World& world = owner.GetWorld();
    const EventContext context{world.Objects(), world.Access(), owner.Handle()};
    owner.clipEvent.Broadcast(context, WeakObjectRef<SkeletalMeshComponent>(owner.Handle()), value);
    // 앞 처리기가 컴포넌트를 파괴했을 수 있다.
    if (CanCall(owner, event.phase == AnimationCompositionEventPhase::Ended)) {
        owner.BroadcastScriptClipEvent(value);
    }
}

void SkeletalMeshAnimationCompositions::Notify(SkeletalMeshComponent& owner,
                                               const AnimationCompositionChange& change) noexcept {
    const bool isFinal = change.kind == AnimationCompositionChangeKind::Ended ||
                         change.kind == AnimationCompositionChangeKind::NotStarted;
    if (!CanCall(owner, isFinal)) {
        return;
    }

    World& world = owner.GetWorld();
    const EventContext context{world.Objects(), world.Access(), owner.Handle()};
    owner.animationCompositionChanged.Broadcast(
        context, WeakObjectRef<SkeletalMeshComponent>(owner.Handle()), change);
    if (CanCall(owner, isFinal)) {
        owner.BroadcastScriptCompositionChange(change);
    }
}

void SkeletalMeshAnimationCompositions::Notify(SkeletalMeshComponent& owner,
                                               const AnimationCompositionNotice& notice) noexcept {
    AnimationCompositionChange change;
    change.kind = skeletal_mesh_animation_compositions::ChangeKind(notice.kind);
    change.composition = notice.asset;
    change.section = notice.section;
    change.interrupted = notice.interrupted;
    change.handle = notice.handle;
    Notify(owner, change);
}

void SkeletalMeshAnimationCompositions::NotifyNotStarted(
    SkeletalMeshComponent& owner, AnimationCompositionHandle handle, AssetId asset,
    AnimationCompositionNotStartedReason reason) noexcept {
    AnimationCompositionChange change;
    change.kind = AnimationCompositionChangeKind::NotStarted;
    change.composition = asset;
    change.reason = reason;
    change.handle = handle;
    Notify(owner, change);
}

} // namespace rocks
