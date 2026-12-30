#include "ClipEventRange.h"

#include <Animation/AnimationClip.h>
#include <AnimationRuntime/ClipEventExtraction.h>
#include <Platform/PlatformMath.h>

namespace rocks {

namespace {

// 한 번에 도는 구간 수의 기본값·상한이다(UE GetAnimNotifies MaxLoopCount).
constexpr uint32 ClipEventMinimumLoopCount = 2;
constexpr uint32 ClipEventMaximumLoopCount = 1000;

} // namespace

Result<void> ExtractClipEvents(Span<const ClipEvent> events, float playLength, float startTime,
                               float deltaTime, bool loop, Array<ClipEventHit>& out) noexcept {
    // UE IsNotifyAvailable: 이벤트가 있고 길이가 양수일 때만 뽑는다.
    if (events.IsEmpty() || !(playLength > 0.0f)) {
        return Result<void>::Success();
    }

    const auto add = [&out](const ClipEventHit& hit) noexcept { return out.TryPushBack(hit); };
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
        if (auto extracted = animation_runtime_detail::VisitClipEventRange(events, playLength,
                                                                           previous, current, add);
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

Result<void> ExtractClipEvents(Span<const ClipEvent> events, float playLength,
                               const ClipTravel& travel, Array<ClipEventHit>& out) noexcept {
    return animation_runtime_detail::VisitClipTravelEvents(
        events, playLength, travel,
        [&out](const ClipEventHit& hit) noexcept { return out.TryPushBack(hit); });
}

} // namespace rocks
