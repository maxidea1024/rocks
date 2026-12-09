#include <Animation/AnimationClip.generated.h>
#include <Animation/AnimationClip.h>
#include <AnimationRuntime/ClipEventExtraction.h>
#include <AnimationRuntime/ClipEventFilterContext.h>
#include <AnimationRuntime/ClipEventQueue.h>
#include <Core/Diagnostics/Log.h>
#include <World/Component.generated.h>
#include <World/Primitives/PrimitiveComponent.generated.h>
#include <World/SceneComponent.generated.h>
#include <World/World.h>
#include <WorldIntegration/Components/AnimationClipShared.h>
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

namespace rocks {

namespace {

constexpr LogCategory LogSkeletalMeshClipEvents{"WorldIntegration.SkeletalMeshClipEvents"};

} // namespace

void SkeletalMeshComponent::GatherPositionClipEvents(float previous, float next) noexcept {
    // UE SetPositionWithPreviousTime: 이전 → 새 위치 구간을 loop 없이 뽑아 다음 이벤트 묶음에
    // 넣는다(다음 TriggerAnimNotifies가 낸다).
    if (!loadedClip_ || suppressNotifyEventDispatch_) {
        return;
    }

    const AnimationClipShared& clip = *loadedClip_;
    if (auto found = ExtractClipEvents(clip.events.View(), clip.playLength, previous,
                                       next - previous, false, clipEventHits_);
        !found) {
        Log::Warning(LogSkeletalMeshClipEvents,
                     "Animation {Asset} position events could not be gathered: {Error}",
                     currentClip_.asset, ErrorCodeName(found.Error()));
        clipEventHits_.Clear();
    }
}

void SkeletalMeshComponent::DispatchClipEvents(float startTime, float move) noexcept {
    // UE bNeedsQueuedAnimEventsDispatched 거짓: 이 프레임 queue는 버리고 활성 구간은 그대로다.
    if (!loadedClip_ || suppressNotifyEventDispatch_) {
        clipEventHits_.Clear();
        return;
    }

    // 처리기가 클립을 바꿔도 이번 묶음의 이벤트 배열이 살아 있게 쥔다.
    const SharedPtr<const AnimationClipShared> keep = loadedClip_;
    const AnimationClipShared& clip = *keep;
    if (clip.events.IsEmpty() && clipEventTracker_.Active().IsEmpty()) {
        clipEventHits_.Clear();
        return;
    }

    if (auto found = ExtractClipEvents(clip.events.View(), clip.playLength, startTime, move,
                                       clipLooping_, clipEventHits_);
        !found) {
        Log::Warning(LogSkeletalMeshClipEvents,
                     "Animation {Asset} events could not be extracted: {Error}", currentClip_.asset,
                     ErrorCodeName(found.Error()));
        clipEventHits_.Clear();
        return;
    }

    // 단일 노드는 동기 그룹 leader이고 weight 1이다. 전용 서버 구분은 네트워크 단계 전이다.
    ClipEventFilterContext filter;
    filter.predictedLod = PredictedLod();
    clipEventQueue_.Clear();
    auto queued = QueueClipEvents(clip.events.View(), &clip, clipEventHits_.View(), filter,
                                  clipEventRandom_, clipEventQueue_);
    clipEventHits_.Clear();
    if (!queued) {
        Log::Warning(LogSkeletalMeshClipEvents,
                     "Animation {Asset} events could not be queued: {Error}", currentClip_.asset,
                     ErrorCodeName(queued.Error()));
        return;
    }

    if (auto updated = clipEventTracker_.Update(clipEventQueue_.View(), clipEventDispatch_);
        !updated) {
        Log::Warning(LogSkeletalMeshClipEvents,
                     "Animation {Asset} event states could not be updated: {Error}",
                     currentClip_.asset, ErrorCodeName(updated.Error()));
        return;
    }

    // UE TriggerAnimNotifies 차례: 일반 → 끝 → 시작 → 진행.
    BroadcastClipEvents(ClipEventPhase::Triggered, clipEventDispatch_.triggered.View(), clip);
    BroadcastClipEvents(ClipEventPhase::Ended, clipEventDispatch_.ended.View(), clip);
    BroadcastClipEvents(ClipEventPhase::Began, clipEventDispatch_.began.View(), clip);
    BroadcastClipEvents(ClipEventPhase::Ticked, clipEventDispatch_.ticked.View(), clip);
}

void SkeletalMeshComponent::EndClipEvents(bool broadcast) noexcept {
    clipEventHits_.Clear();
    if (clipEventTracker_.Active().IsEmpty()) {
        return;
    }

    // 해제 중·꺼진 발행·사본 없음은 끝을 내지 않고 비운다(38.10절 CM7e3).
    if (!broadcast || !loadedClip_ || suppressNotifyEventDispatch_ || !HasWorld()) {
        clipEventTracker_.Reset();
        return;
    }

    const SharedPtr<const AnimationClipShared> keep = loadedClip_;
    if (auto ended = clipEventTracker_.EndAll(clipEventEndDispatch_); !ended) {
        Log::Warning(LogSkeletalMeshClipEvents,
                     "Animation {Asset} active event states could not be ended: {Error}",
                     currentClip_.asset, ErrorCodeName(ended.Error()));
        clipEventTracker_.Reset();
        return;
    }

    BroadcastClipEvents(ClipEventPhase::Ended, clipEventEndDispatch_.ended.View(), *keep);
}

void SkeletalMeshComponent::BroadcastClipEvents(ClipEventPhase phase,
                                                Span<const DispatchedClipEvent> events,
                                                const AnimationClipShared& clip) noexcept {
    if (events.IsEmpty()) {
        return;
    }

    // 파괴 대기 컴포넌트는 알리지 않는다(PrimitiveComponent 이벤트와 같은 규칙).
    World& world = GetWorld();
    auto state = world.GetComponentState(Handle());
    if (!state || state.Value() == ComponentState::PendingDestroy) {
        return;
    }

    const EventContext context{world.Objects(), world.Access(), Handle()};
    for (const DispatchedClipEvent& dispatched : events) {
        const QueuedClipEvent& queued = dispatched.event;
        if (queued.source != &clip || queued.eventIndex >= clip.events.Size()) {
            // tracker는 이 클립 사본의 queue만 받는다(클립을 바꾸기 전에 끝을 낸다) — 계약
            // 위반이다.
            Log::Error(LogSkeletalMeshClipEvents,
                       "Animation {Asset} event {Index} does not belong to the loaded clip copy",
                       currentClip_.asset, queued.eventIndex);
            continue;
        }

        const ClipEvent& source = clip.events[queued.eventIndex];
        SkeletalMeshClipEvent value;
        value.phase = phase;
        value.name = source.name;
        value.type = source.type;
        value.time = source.time;
        value.duration = source.duration;
        value.instanceId = dispatched.instanceId;
        value.reachedEnd = queued.reachedEnd;
        clipEvent.Broadcast(context, WeakObjectRef<SkeletalMeshComponent>(Handle()), value);
    }
}

} // namespace rocks
