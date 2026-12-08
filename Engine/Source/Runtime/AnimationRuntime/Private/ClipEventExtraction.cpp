#include <Animation/AnimationClip.h>
#include <AnimationRuntime/ClipEventExtraction.h>
#include <Platform/PlatformMath.h>

namespace rocks {

namespace {

// 시간 0·끝에 놓인 이벤트를 안쪽으로 옮기는 양이다(UE NOTIFY_TRIGGER_OFFSET =
// UE_KINDA_SMALL_NUMBER).
constexpr float ClipEventTriggerOffset = 1.0e-4f;
// 한 번에 도는 구간 수의 기본값·상한이다(UE GetAnimNotifies MaxLoopCount).
constexpr uint32 ClipEventMinimumLoopCount = 2;
constexpr uint32 ClipEventMaximumLoopCount = 1000;

// UE CalculateOffsetForNotify + GetTriggerTimeOffsetForType(정확 비교).
float ClipEventOffset(float time, float playLength) noexcept {
    if (time == 0.0f) {
        return ClipEventTriggerOffset;
    }

    if (time == playLength) {
        return -ClipEventTriggerOffset;
    }

    return 0.0f;
}

bool IsClipEventState(const ClipEvent& event) noexcept {
    return event.duration > 0.0f;
}

// UE GetTriggerTime.
float ClipEventStartTime(const ClipEvent& event, float playLength) noexcept {
    return event.time + ClipEventOffset(event.time, playLength);
}

// UE GetEndTriggerTime.
float ClipEventEndTime(const ClipEvent& event, float playLength) noexcept {
    const float start = ClipEventStartTime(event, playLength);
    if (!IsClipEventState(event)) {
        return start;
    }

    return start + event.duration + ClipEventOffset(event.time + event.duration, playLength);
}

// UE GetAnimNotifiesFromDeltaPositions.
Result<void> ExtractClipEventRange(Span<const ClipEvent> events, float playLength, float previous,
                                   float current, Array<ClipEventHit>& out) noexcept {
    const bool backwards = current < previous;
    for (usize index = 0; index < events.Size(); ++index) {
        const float start = ClipEventStartTime(events[index], playLength);
        const float end = ClipEventEndTime(events[index], playLength);
        ClipEventHit hit;
        hit.eventIndex = static_cast<uint32>(index);
        if (backwards) {
            if (!(start < previous && end >= current)) {
                continue;
            }

            hit.reachedEnd = current <= math::Max(start, 0.0f);
        } else {
            if (!(start <= current && end > previous)) {
                continue;
            }

            hit.reachedEnd = current >= end;
        }

        if (auto pushed = out.TryPushBack(hit); !pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
}

} // namespace

Result<void> ExtractClipEvents(Span<const ClipEvent> events, float playLength, float startTime,
                               float deltaTime, bool loop, Array<ClipEventHit>& out) noexcept {
    // UE IsNotifyAvailable: 이벤트가 있고 길이가 양수일 때만 뽑는다.
    if (events.IsEmpty() || !(playLength > 0.0f)) {
        return Result<void>::Success();
    }

    const bool backwards = deltaTime < 0.0f;
    float previous = startTime;
    float current = startTime;
    float remaining = deltaTime;
    uint32 maximumLoops = ClipEventMinimumLoopCount;
    if (math::Abs(deltaTime) > playLength) {
        if (backwards) {
            // UE uint32(음수)는 x64에서 큰 값 → 1000이다(8.1절 결정 — ARM64는 2).
            maximumLoops = ClipEventMaximumLoopCount;
        } else {
            const float laps = deltaTime / playLength;
            if (laps >= static_cast<float>(ClipEventMaximumLoopCount)) {
                maximumLoops = ClipEventMaximumLoopCount;
            } else if (static_cast<uint32>(laps) > ClipEventMinimumLoopCount) {
                maximumLoops = static_cast<uint32>(laps);
            }
        }
    }

    for (uint32 lap = 0; lap < maximumLoops; ++lap) {
        // UE AdvanceTime(false, …): 범위를 넘으면 끝에 붙이고 끝났다고 본다.
        const float next = current + remaining;
        const bool finished = next < 0.0f || next > playLength;
        current = finished ? math::Clamp(next, 0.0f, playLength) : next;
        if (auto extracted = ExtractClipEventRange(events, playLength, previous, current, out);
            !extracted) {
            return extracted;
        }

        if (!finished || !loop) {
            break;
        }

        remaining -= current - previous;
        previous = backwards ? playLength : 0.0f;
        current = previous;
    }

    return Result<void>::Success();
}

} // namespace rocks
