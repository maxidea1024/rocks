#pragma once

#include <Animation/AnimationClip.h>
#include <AnimationRuntime/ClipEventHit.h>
#include <AnimationRuntime/ClipTravel.h>
#include <Core/Containers/Span.h>
#include <Core/Math/MathUtility.h>
#include <Core/Result.h>

// 클립 이벤트 뽑기의 구간 판정이다(Docs/Design/AnimationRuntime 8.1절).
namespace rocks::animation_runtime_detail {

// 시간 0·끝에 놓인 이벤트를 안쪽으로 옮기는 양이다(UE NOTIFY_TRIGGER_OFFSET =
// UE_KINDA_SMALL_NUMBER).
inline constexpr float ClipEventTriggerOffset = 1.0e-4f;

// UE CalculateOffsetForNotify + GetTriggerTimeOffsetForType(정확 비교).
inline float ClipEventOffset(float time, float playLength) noexcept {
    if (time == 0.0f) {
        return ClipEventTriggerOffset;
    }

    if (time == playLength) {
        return -ClipEventTriggerOffset;
    }

    return 0.0f;
}

// UE GetTriggerTime.
inline float ClipEventStartTime(const ClipEvent& event, float playLength) noexcept {
    return event.time + ClipEventOffset(event.time, playLength);
}

// UE GetEndTriggerTime.
inline float ClipEventEndTime(const ClipEvent& event, float playLength) noexcept {
    const float start = ClipEventStartTime(event, playLength);
    if (!(event.duration > 0.0f)) {
        return start;
    }

    return start + event.duration + ClipEventOffset(event.time + event.duration, playLength);
}

// previous에서 current까지 바로 간 구간에 걸린 이벤트마다 add(ClipEventHit)를 부른다(UE
// GetAnimNotifiesFromDeltaPositions). add가 실패하면 그 오류로 끝난다.
template <typename Add>
Result<void> VisitClipEventRange(Span<const ClipEvent> events, float playLength, float previous,
                                 float current, const Add& add) noexcept {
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

        if (auto added = add(hit); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

// travel이 지나간 구간에 걸린 이벤트마다 add(ClipEventHit)를 지나간 순서로 부른다.
template <typename Add>
Result<void> VisitClipTravelEvents(Span<const ClipEvent> events, float playLength,
                                   const ClipTravel& travel, const Add& add) noexcept {
    if (events.IsEmpty() || !(playLength > 0.0f)) {
        return Result<void>::Success();
    }

    const float start = static_cast<float>(travel.startSeconds);
    const float end = static_cast<float>(travel.endSeconds);
    if (travel.loops == 0) {
        return VisitClipEventRange(events, playLength, start, end, add);
    }

    const bool forward = travel.loops > 0;
    const float exit = forward ? playLength : 0.0f;
    const float entry = forward ? 0.0f : playLength;
    if (auto visited = VisitClipEventRange(events, playLength, start, exit, add); !visited) {
        return visited;
    }

    for (int32 lap = math::Abs(travel.loops); lap > 1; --lap) {
        if (auto visited = VisitClipEventRange(events, playLength, entry, exit, add); !visited) {
            return visited;
        }
    }

    return VisitClipEventRange(events, playLength, entry, end, add);
}

} // namespace rocks::animation_runtime_detail
