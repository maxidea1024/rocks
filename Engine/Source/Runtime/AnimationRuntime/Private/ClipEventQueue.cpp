#include <Animation/AnimationClip.h>
#include <AnimationRuntime/ClipEventQueue.h>
#include <Core/Assert.h>
#include <Core/Math/RandomStream.h>

namespace rocks {

namespace {

// UE FAnimNotifyQueue::PassesFiltering.
bool PassesClipEventFilter(const ClipEvent& event, int32 predictedLod) noexcept {
    switch (event.filterType) {
    case ClipEventFilterType::NoFiltering:
        return true;
    case ClipEventFilterType::Lod:
        return event.filterLod > predictedLod;
    }

    ROCKS_ASSERT(false);
    return true;
}

QueuedClipEvent* FindQueuedEvent(Array<QueuedClipEvent>& queue, const void* source,
                                 uint32 eventIndex) noexcept {
    for (QueuedClipEvent& queued : queue) {
        if (queued.source == source && queued.eventIndex == eventIndex) {
            return &queued;
        }
    }

    return nullptr;
}

} // namespace

Result<void> QueueClipEvents(Span<const ClipEvent> events, const void* source,
                             Span<const ClipEventHit> hits, const ClipEventFilterContext& context,
                             RandomStream& random, Array<QueuedClipEvent>& queue) noexcept {
    for (const ClipEventHit& hit : hits) {
        ROCKS_ASSERT(hit.eventIndex < events.Size());
        const ClipEvent& event = events[hit.eventIndex];
        const bool isState = event.duration > 0.0f;
        if (!(context.sourceIsLeader || event.triggerOnFollower) ||
            !(event.triggerOnDedicatedServer || !context.dedicatedServer) ||
            !(event.triggerWeightThreshold <= context.instanceWeight) ||
            !PassesClipEventFilter(event, context.predictedLod) ||
            !(isState || random.NextFloat01() < event.triggerChance)) {
            continue;
        }

        QueuedClipEvent* const existing =
            isState ? FindQueuedEvent(queue, source, hit.eventIndex) : nullptr;
        if (existing != nullptr) {
            existing->fromInactive = existing->fromInactive && context.inactive;
            continue;
        }

        QueuedClipEvent queued;
        queued.source = source;
        queued.eventIndex = hit.eventIndex;
        queued.reachedEnd = hit.reachedEnd;
        queued.isState = isState;
        queued.fromInactive = context.inactive;
        if (auto pushed = queue.TryPushBack(queued); !pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
}

} // namespace rocks
