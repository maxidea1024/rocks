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
    if (clipEvents_.isDispatching && source.Identity() != clipEvents_.source) {
        Log::Warning(LogSkeletalMeshClipEvents,
                     "Animation {Asset} position events requested inside an event handler of "
                     "another clip were dropped",
                     source.asset);
        return;
    }

    if (!source.HasEvents() && clipEvents_.tracker.Active().IsEmpty()) {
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

    if (clipEvents_.isDispatching) {
        return;
    }

    clipEvents_.isDispatching = true;
    clipEvents_.source = source.Identity();
    RunClipEventRounds(source);
    clipEvents_.source = nullptr;
    clipEvents_.isDispatching = false;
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
    for (uint32 round = 0; round < MaxClipEventRounds && !clipEvents_.endPending; ++round) {
        if (round != 0 && !HasClipEventHits()) {
            break;
        }

        // 단일 노드는 동기 그룹 leader이고 weight 1이다. 블렌드의 표본 가중은 거르는 데 쓰지
        // 않는다.
        ClipEventFilterContext filter;
        filter.predictedLod = PredictedLod();
        filter.dedicatedServer = IsOnDedicatedServer();
        clipEvents_.queue.Clear();
        // 이벤트의 출처는 클립 데이터의 주소다(SkeletalMeshAnimationSource::FindClip).
        const AnimationClipData* clip = source.clip.Get();
        auto queued = clip != nullptr
                          ? QueueClipEvents(clip->events.View(), clip, clipEventHits_.View(),
                                            filter, clipEventRandom_, clipEvents_.queue)
                          : QueueAnimationBlendEvents(*source.blend, blendEventHits_.View(), filter,
                                                      clipEventRandom_, clipEvents_.queue);
        ClearClipEventHits();
        if (!queued) {
            Log::Warning(LogSkeletalMeshClipEvents,
                         "Animation {Asset} events could not be queued: {Error}", source.asset,
                         ErrorCodeName(queued.Error()));
            break;
        }

        if (!BroadcastQueuedEvents(source, clipEvents_)) {
            break;
        }
    }

    if (!clipEvents_.endPending && HasClipEventHits()) {
        Log::Warning(LogSkeletalMeshClipEvents,
                     "Animation {Asset} event handlers kept moving the position for {Rounds} "
                     "rounds; the remaining position events were dropped",
                     source.asset, MaxClipEventRounds);
        ClearClipEventHits();
    }

    // 처리기가 요청한 끝(클립 교체·단일 노드 끝)은 이번 프레임 목록을 다 낸 뒤 낸다(짝이 깨지지
    // 않게 — UE도 처리기 안 교체의 끝을 다음 TriggerAnimNotifies에서 낸다).
    if (clipEvents_.endPending) {
        clipEvents_.endPending = false;
        if (HasClipEventHits()) {
            Log::Warning(LogSkeletalMeshClipEvents,
                         "Animation {Asset} position events requested before an event handler "
                         "changed the clip were dropped",
                         source.asset);
            ClearClipEventHits();
        }

        EndActiveClipEvents(source, clipEvents_);
    }
}

bool SkeletalMeshComponent::BroadcastQueuedEvents(const SkeletalMeshAnimationSource& source,
                                                  SkeletalMeshClipEventChannel& channel) noexcept {
    if (auto updated = channel.tracker.Update(channel.queue.View(), channel.dispatch); !updated) {
        Log::Warning(LogSkeletalMeshClipEvents,
                     "Animation {Asset} event states could not be updated: {Error}", source.asset,
                     ErrorCodeName(updated.Error()));
        return false;
    }

    // UE TriggerAnimNotifies 차례: 일반 → 끝 → 시작 → 진행.
    BroadcastClipEvents(ClipEventPhase::Triggered, channel.dispatch.triggered.View(), source);
    BroadcastClipEvents(ClipEventPhase::Ended, channel.dispatch.ended.View(), source);
    BroadcastClipEvents(ClipEventPhase::Began, channel.dispatch.began.View(), source);
    BroadcastClipEvents(ClipEventPhase::Ticked, channel.dispatch.ticked.View(), source);
    return true;
}

void SkeletalMeshComponent::SendAnimationGraphEvents(bool sendsClipEvents) noexcept {
    if (graphPlayback_) {
        SendGraphEvents(*graphPlayback_, clipEvents_, sendsClipEvents);
    }
}

void SkeletalMeshComponent::SendGraphEvents(SkeletalMeshGraphPlayback& playback,
                                            SkeletalMeshClipEventChannel& channel,
                                            bool sendsClipEvents) noexcept {
    // 갱신이 실패했으면 이벤트가 없고, 그때는 진행 중인 구간도 그대로 둔다.
    if (!playback.HasEvents()) {
        return;
    }

    // 처리기가 그래프를 바꿔도 이번 목록과 자료가 살아 있게 옮겨 담는다.
    const SkeletalMeshAnimationSource source = playback.Source();
    ROCKS_ASSERT(source.graph && !channel.isDispatching);
    Array<AnimationStateChange> changes = playback.TakeStateChanges();
    channel.queue.Clear();
    if (sendsClipEvents) {
        if (auto taken = channel.queue.TryAppend(playback.Events()); !taken) {
            sendsClipEvents = false;
            Log::Warning(LogSkeletalMeshClipEvents,
                         "Animation graph {Asset} events could not be queued: {Error}",
                         source.asset, ErrorCodeName(taken.Error()));
        }
    }

    playback.ClearEvents();
    sendsClipEvents =
        sendsClipEvents && (!channel.queue.IsEmpty() || !channel.tracker.Active().IsEmpty());
    if (changes.IsEmpty() && !sendsClipEvents) {
        if (channel.tracker.Active().IsEmpty()) {
            playback.OnEventsSent();
        }

        return;
    }

    channel.isDispatching = true;
    channel.source = source.Identity();
    BroadcastStateChanges(changes.View());
    const bool sent = sendsClipEvents && BroadcastQueuedEvents(source, channel);

    // 처리기가 그래프를 바꿨으면 이번 목록을 다 낸 뒤 끝낸다.
    if (channel.endPending) {
        channel.endPending = false;
        EndActiveClipEvents(source, channel);
    }

    channel.source = nullptr;
    channel.isDispatching = false;
    playback.ReuseStateChanges(Move(changes));
    // 끝을 내지 못한 구간이 있으면 물러난 레이어의 클립이 아직 필요하다.
    if (sent || channel.tracker.Active().IsEmpty()) {
        playback.OnEventsSent();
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
        // 처리기가 컴포넌트를 파괴했으면 스크립트에도 내지 않는다.
        const auto after = world.GetComponentState(Handle());
        if (!after || after.Value() == ComponentState::PendingDestroy) {
            return;
        }

        BroadcastScriptStateChange(change);
    }
}

void SkeletalMeshComponent::EndActiveClipEvents(const SkeletalMeshAnimationSource& source,
                                                SkeletalMeshClipEventChannel& channel) noexcept {
    if (auto ended = channel.tracker.EndAll(channel.endDispatch); !ended) {
        Log::Warning(LogSkeletalMeshClipEvents,
                     "Animation {Asset} active event states could not be ended: {Error}",
                     source.asset, ErrorCodeName(ended.Error()));
        channel.tracker.Reset();
        return;
    }

    BroadcastClipEvents(ClipEventPhase::Ended, channel.endDispatch.ended.View(), source);
    // 활성 구간을 다 끝냈으니 Ended 처리기가 다시 요청한 끝은 이미 채워졌다.
    channel.endPending = false;
    // Ended 처리기가 옮긴 위치는 끝나는 클립의 것이라 내지 않는다. 위치는 주 재생에만 있다.
    if (&channel == &clipEvents_ && HasClipEventHits()) {
        Log::Warning(LogSkeletalMeshClipEvents,
                     "Animation {Asset} position events requested while its event states ended "
                     "were dropped",
                     source.asset);
        ClearClipEventHits();
    }
}

void SkeletalMeshComponent::EndClipEvents(bool broadcast) noexcept {
    EndClipEvents(AnimationSource(), clipEvents_, broadcast);
}

void SkeletalMeshComponent::EndClipEvents(const SkeletalMeshAnimationSource& source,
                                          SkeletalMeshClipEventChannel& channel,
                                          bool broadcast) noexcept {
    // 발행 중이면 모은 구간은 끝을 낸 뒤 버린다(RunClipEventRounds가 Warning). 아니면 남은 구간이
    // 없다(SetPosition은 바로 낸다).
    if (&channel == &clipEvents_ && !channel.isDispatching) {
        ClearClipEventHits();
    }

    // 발행 중(처리기 안)이면 바깥 발행이 이번 프레임 목록을 다 낸 뒤 바깥이 쥔 사본으로 끝을
    // 낸다(처리기가 사본을 놓고 새 사본을 넣어도 — 끝은 옛 사본 몫이다). 활성 구간이 없어도 표지를
    // 세워 옛 클립의 남은 차례(모은 SetPosition 구간)를 멈춘다.
    if (broadcast && channel.isDispatching) {
        channel.endPending = true;
        return;
    }

    if (channel.tracker.Active().IsEmpty()) {
        return;
    }

    // 끝을 내지 않는 경우(World 철거 중)와 낼 사본이 없는 경우는 비우기만 한다.
    if (!broadcast || source.IsEmpty() || !HasWorld()) {
        channel.endPending = false;
        channel.tracker.Reset();
        return;
    }

    channel.isDispatching = true;
    channel.source = source.Identity();
    EndActiveClipEvents(source, channel);
    channel.source = nullptr;
    channel.isDispatching = false;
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
        value.settings = event.settings.IsEmpty() ? nullptr : &event.settings;
        clipEvent.Broadcast(context, WeakObjectRef<SkeletalMeshComponent>(Handle()), value);
        if (canCall()) {
            BroadcastScriptClipEvent(value);
        }
    }
}

} // namespace rocks
