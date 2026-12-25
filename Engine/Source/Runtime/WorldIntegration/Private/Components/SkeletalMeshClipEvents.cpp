#include <Animation/AnimationClip.generated.h>
#include <Animation/AnimationClip.h>
#include <AnimationGraph/AnimationStateChange.generated.h>
#include <AnimationGraph/AnimationStateChange.h>
#include <AnimationRuntime/Blend/AnimationBlendExtraction.h>
#include <AnimationRuntime/ClipEventExtraction.h>
#include <AnimationRuntime/ClipEventFilterContext.h>
#include <AnimationRuntime/ClipEventQueue.h>
#include <Core/Assert.h>
#include <Core/Diagnostics/Log.h>
#include <World/Component.generated.h>
#include <World/Primitives/PrimitiveComponent.generated.h>
#include <World/SceneComponent.generated.h>
#include <World/World.h>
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

#include "SkeletalMeshAnimationSource.h"
#include "SkeletalMeshGraphPlayback.h"

namespace rocks {

namespace {

constexpr LogCategory LogSkeletalMeshClipEvents{"WorldIntegration.SkeletalMeshClipEvents"};

} // namespace

void SkeletalMeshComponent::DispatchClipEvents(
    const ClipTravel& travel, Span<const AnimationBlendSamplePlayback> samples) noexcept {
    // 처리기가 클립을 바꿔도 이번 발행의 이벤트 배열이 살아 있게 쥔다.
    const SkeletalMeshAnimationSource source = AnimationSource();
    if (source.IsEmpty()) {
        return;
    }

    // 처리기 안(발행 중)에서 부른 SetPosition: 같은 재생 자료면 구간을 모아 바깥 발행이 끝난 뒤
    // 이어 낸다. 처리기가 클립을 바꾼 뒤의 구간은 낼 수 없다(옛 사본 차례가 끝나지 않았다).
    if (clipEventsDispatching_ && source.Identity() != clipEventSource_) {
        Log::Warning(LogSkeletalMeshClipEvents,
                     "Animation {Asset} position events requested inside an event handler of "
                     "another clip were dropped",
                     source.asset);
        return;
    }

    if (!source.HasEvents() && clipEventTracker_.Active().IsEmpty()) {
        return;
    }

    auto found = source.clip ? ExtractClipEvents(source.clip->events.View(),
                                                 source.clip->playLength, travel, clipEventHits_)
                             : ExtractAnimationBlendEvents(*source.blend, samples, blendEventHits_);
    if (!found) {
        Log::Warning(LogSkeletalMeshClipEvents,
                     "Animation {Asset} events could not be extracted: {Error}", source.asset,
                     ErrorCodeName(found.Error()));
        ClearClipEventHits();
        return;
    }

    if (clipEventsDispatching_) {
        return;
    }

    clipEventsDispatching_ = true;
    clipEventSource_ = source.Identity();
    RunClipEventRounds(source);
    clipEventSource_ = nullptr;
    clipEventsDispatching_ = false;
}

bool SkeletalMeshComponent::HasClipEventHits() const noexcept {
    return !clipEventHits_.IsEmpty() || !blendEventHits_.IsEmpty();
}

void SkeletalMeshComponent::ClearClipEventHits() noexcept {
    clipEventHits_.Clear();
    blendEventHits_.Clear();
}

void SkeletalMeshComponent::RunClipEventRounds(const SkeletalMeshAnimationSource& source) noexcept {
    // 첫 차례는 hits가 비어도 돈다(이번 구간에 안 걸린 활성 구간을 끝낸다). 다음 차례는 처리기가
    // 부른 SetPosition 구간이다(UE도 그 자리에서 TriggerAnimNotifies를 다시 부른다).
    for (uint32 round = 0; round < MaxClipEventRounds && !clipEventEndPending_; ++round) {
        if (round != 0 && !HasClipEventHits()) {
            break;
        }

        // 단일 노드는 동기 그룹 leader이고 weight 1이다. 블렌드의 표본 가중은 거르는 데 쓰지
        // 않는다.
        ClipEventFilterContext filter;
        filter.predictedLod = PredictedLod();
        filter.dedicatedServer = IsOnDedicatedServer();
        clipEventQueue_.Clear();
        // 이벤트의 출처는 클립 데이터의 주소다(SkeletalMeshAnimationSource::FindClip).
        const AnimationClipData* clip = source.clip.Get();
        auto queued = clip != nullptr
                          ? QueueClipEvents(clip->events.View(), clip, clipEventHits_.View(),
                                            filter, clipEventRandom_, clipEventQueue_)
                          : QueueAnimationBlendEvents(*source.blend, blendEventHits_.View(), filter,
                                                      clipEventRandom_, clipEventQueue_);
        ClearClipEventHits();
        if (!queued) {
            Log::Warning(LogSkeletalMeshClipEvents,
                         "Animation {Asset} events could not be queued: {Error}", source.asset,
                         ErrorCodeName(queued.Error()));
            break;
        }

        if (!BroadcastQueuedEvents(source)) {
            break;
        }
    }

    if (!clipEventEndPending_ && HasClipEventHits()) {
        Log::Warning(LogSkeletalMeshClipEvents,
                     "Animation {Asset} event handlers kept moving the position for {Rounds} "
                     "rounds; the remaining position events were dropped",
                     source.asset, MaxClipEventRounds);
        ClearClipEventHits();
    }

    // 처리기가 요청한 끝(클립 교체·단일 노드 끝)은 이번 프레임 목록을 다 낸 뒤 낸다(짝이 깨지지
    // 않게 — UE도 처리기 안 교체의 끝을 다음 TriggerAnimNotifies에서 낸다).
    if (clipEventEndPending_) {
        clipEventEndPending_ = false;
        if (HasClipEventHits()) {
            Log::Warning(LogSkeletalMeshClipEvents,
                         "Animation {Asset} position events requested before an event handler "
                         "changed the clip were dropped",
                         source.asset);
            ClearClipEventHits();
        }

        EndActiveClipEvents(source);
    }
}

bool SkeletalMeshComponent::BroadcastQueuedEvents(
    const SkeletalMeshAnimationSource& source) noexcept {
    if (auto updated = clipEventTracker_.Update(clipEventQueue_.View(), clipEventDispatch_);
        !updated) {
        Log::Warning(LogSkeletalMeshClipEvents,
                     "Animation {Asset} event states could not be updated: {Error}", source.asset,
                     ErrorCodeName(updated.Error()));
        return false;
    }

    // UE TriggerAnimNotifies 차례: 일반 → 끝 → 시작 → 진행.
    BroadcastClipEvents(ClipEventPhase::Triggered, clipEventDispatch_.triggered.View(), source);
    BroadcastClipEvents(ClipEventPhase::Ended, clipEventDispatch_.ended.View(), source);
    BroadcastClipEvents(ClipEventPhase::Began, clipEventDispatch_.began.View(), source);
    BroadcastClipEvents(ClipEventPhase::Ticked, clipEventDispatch_.ticked.View(), source);
    return true;
}

void SkeletalMeshComponent::SendAnimationGraphEvents(bool sendsClipEvents) noexcept {
    // 갱신이 실패했으면 이벤트가 없고, 그때는 진행 중인 구간도 그대로 둔다.
    if (!graphPlayback_ || !graphPlayback_->HasEvents()) {
        return;
    }

    // 처리기가 그래프를 바꿔도 이번 목록과 자료가 살아 있게 옮겨 담는다.
    const SkeletalMeshAnimationSource source = AnimationSource();
    ROCKS_ASSERT(source.graph && !clipEventsDispatching_);
    Array<AnimationStateChange> changes = graphPlayback_->TakeStateChanges();
    clipEventQueue_.Clear();
    if (sendsClipEvents) {
        if (auto taken = clipEventQueue_.TryAppend(graphPlayback_->Events()); !taken) {
            sendsClipEvents = false;
            Log::Warning(LogSkeletalMeshClipEvents,
                         "Animation graph {Asset} events could not be queued: {Error}",
                         source.asset, ErrorCodeName(taken.Error()));
        }
    }

    graphPlayback_->ClearEvents();
    sendsClipEvents =
        sendsClipEvents && (!clipEventQueue_.IsEmpty() || !clipEventTracker_.Active().IsEmpty());
    if (changes.IsEmpty() && !sendsClipEvents) {
        return;
    }

    clipEventsDispatching_ = true;
    clipEventSource_ = source.Identity();
    BroadcastStateChanges(changes.View());
    if (sendsClipEvents) {
        (void)BroadcastQueuedEvents(source);
    }

    // 처리기가 그래프를 바꿨으면 이번 목록을 다 낸 뒤 끝낸다.
    if (clipEventEndPending_) {
        clipEventEndPending_ = false;
        EndActiveClipEvents(source);
    }

    clipEventSource_ = nullptr;
    clipEventsDispatching_ = false;
    // 처리기가 그래프를 바꿨거나 없앴을 수 있다.
    if (graphPlayback_) {
        graphPlayback_->ReuseStateChanges(Move(changes));
    }
}

void SkeletalMeshComponent::BroadcastStateChanges(
    Span<const AnimationStateChange> changes) noexcept {
    World& world = GetWorld();
    const EventContext context{world.Objects(), world.Access(), Handle()};
    for (const AnimationStateChange& change : changes) {
        // 처리기가 컴포넌트를 파괴했으면 멈춘다.
        const auto state = world.GetComponentState(Handle());
        if (!state || state.Value() == ComponentState::PendingDestroy) {
            return;
        }

        animationStateChanged.Broadcast(context, WeakObjectRef<SkeletalMeshComponent>(Handle()),
                                        change);
    }
}

void SkeletalMeshComponent::EndActiveClipEvents(
    const SkeletalMeshAnimationSource& source) noexcept {
    if (auto ended = clipEventTracker_.EndAll(clipEventEndDispatch_); !ended) {
        Log::Warning(LogSkeletalMeshClipEvents,
                     "Animation {Asset} active event states could not be ended: {Error}",
                     source.asset, ErrorCodeName(ended.Error()));
        clipEventTracker_.Reset();
        return;
    }

    BroadcastClipEvents(ClipEventPhase::Ended, clipEventEndDispatch_.ended.View(), source);
    // 활성 구간을 다 끝냈으니 Ended 처리기가 다시 요청한 끝은 이미 채워졌다.
    clipEventEndPending_ = false;
    // Ended 처리기가 옮긴 위치는 끝나는 클립의 것이라 내지 않는다.
    if (HasClipEventHits()) {
        Log::Warning(LogSkeletalMeshClipEvents,
                     "Animation {Asset} position events requested while its event states ended "
                     "were dropped",
                     source.asset);
        ClearClipEventHits();
    }
}

void SkeletalMeshComponent::EndClipEvents(bool broadcast) noexcept {
    EndClipEvents(AnimationSource(), broadcast);
}

void SkeletalMeshComponent::EndClipEvents(const SkeletalMeshAnimationSource& source,
                                          bool broadcast) noexcept {
    // 발행 중이면 모은 구간은 끝을 낸 뒤 버린다(RunClipEventRounds가 Warning). 아니면 남은 구간이
    // 없다(SetPosition은 바로 낸다).
    if (!clipEventsDispatching_) {
        ClearClipEventHits();
    }

    // 발행 중(처리기 안)이면 바깥 발행이 이번 프레임 목록을 다 낸 뒤 바깥이 쥔 사본으로 끝을
    // 낸다(처리기가 사본을 놓고 새 사본을 넣어도 — 끝은 옛 사본 몫이다). 활성 구간이 없어도 표지를
    // 세워 옛 클립의 남은 차례(모은 SetPosition 구간)를 멈춘다.
    if (broadcast && clipEventsDispatching_) {
        clipEventEndPending_ = true;
        return;
    }

    if (clipEventTracker_.Active().IsEmpty()) {
        return;
    }

    // 끝을 내지 않는 경우(World 철거 중)와 낼 사본이 없는 경우는 비우기만 한다.
    if (!broadcast || source.IsEmpty() || !HasWorld()) {
        clipEventEndPending_ = false;
        clipEventTracker_.Reset();
        return;
    }

    clipEventsDispatching_ = true;
    clipEventSource_ = source.Identity();
    EndActiveClipEvents(source);
    clipEventSource_ = nullptr;
    clipEventsDispatching_ = false;
}

void SkeletalMeshComponent::BroadcastClipEvents(
    ClipEventPhase phase, Span<const DispatchedClipEvent> events,
    const SkeletalMeshAnimationSource& source) noexcept {
    if (events.IsEmpty()) {
        return;
    }

    World& world = GetWorld();
    const EventContext context{world.Objects(), world.Access(), Handle()};
    // 처리기가 컴포넌트를 파괴할 수 있어 처리기를 부를 때마다 본다. 파괴 대기면 Ended만
    // 낸다(Began에서 잡은 것을 정리할 기회 — UE OnComponentDestroyed → EndNotifyStates).
    const auto canCall = [&]() noexcept {
        auto state = world.GetComponentState(Handle());
        return state &&
               (state.Value() != ComponentState::PendingDestroy || phase == ClipEventPhase::Ended);
    };
    for (const DispatchedClipEvent& dispatched : events) {
        if (!canCall()) {
            return;
        }

        const QueuedClipEvent& queued = dispatched.event;
        // 상태 기계의 알림이다. 클립에 없는 이벤트라 이름만 있다.
        if (!queued.name.IsNone()) {
            SkeletalMeshClipEvent notice;
            notice.phase = phase;
            notice.name = queued.name;
            clipEvent.Broadcast(context, WeakObjectRef<SkeletalMeshComponent>(Handle()), notice);
            if (canCall()) {
                BroadcastScriptClipEvent(notice);
            }

            continue;
        }

        const AnimationClipData* clip = source.FindClip(queued.source);
        if (clip == nullptr || queued.eventIndex >= clip->events.Size()) {
            // tracker는 이 클립 사본의 queue만 받는다(클립을 바꾸기 전에 끝을 낸다) — 계약
            // 위반이다.
            Log::Error(LogSkeletalMeshClipEvents,
                       "Animation {Asset} event {Index} does not belong to the loaded clip copy",
                       source.asset, queued.eventIndex);
            continue;
        }

        const ClipEvent& event = clip->events[queued.eventIndex];
        SkeletalMeshClipEvent value;
        value.phase = phase;
        value.name = event.name;
        value.type = event.type;
        value.time = event.time;
        value.duration = event.duration;
        value.instanceId = dispatched.instanceId;
        value.reachedEnd = queued.reachedEnd;
        clipEvent.Broadcast(context, WeakObjectRef<SkeletalMeshComponent>(Handle()), value);
        if (canCall()) {
            BroadcastScriptClipEvent(value);
        }
    }
}

} // namespace rocks
