#include <AnimationRuntime/Composition/AnimationCompositionSegmentPosition.h>
#include <Core/Math/MathUtility.h>
#include <MotionWarping/CollectMotionWarpWindows.h>
#include <MotionWarping/MotionWarpEventSettings.generated.h>
#include <MotionWarping/RootMotionScaleEventSettings.generated.h>

// 타임라인의 구간을 모은다(Docs/Design/MotionWarping 2.1절).
namespace rocks {
namespace motion_warp_windows {

class WindowCollector {
public:
    WindowCollector(const AnimationCompositionData& composition,
                    Array<MotionWarpWindow>& out) noexcept
        : composition_(composition), out_(out) {
    }

    Result<void> CollectOwn() noexcept;
    Result<void> CollectClips() noexcept;

private:
    // event가 구간의 설정을 실었으면 [start, end]의 구간을 더한다. start >= end면 더하지 않는다.
    Result<void> Add(const ClipEvent& event, float start, float end) noexcept;

    // 길이가 clipLength인 클립의 구간 event가 segment의 loop번째 반복에서 놓이는 구간을 더한다.
    Result<void> AddFromClip(const ClipEvent& event, float clipLength,
                             const AnimationCompositionPlacedSegment& segment,
                             uint32 loop) noexcept;

    // 허용 오차 안에서 가장 가까운 섹션의 시작이다. 없으면 time 그대로다.
    float SnapToSection(float time) const noexcept;

    const AnimationCompositionData& composition_;
    Array<MotionWarpWindow>& out_;
};

bool HasWindowSettings(const ClipEvent& event) noexcept {
    return event.settings.GetAs<MotionWarpEventSettings>() != nullptr ||
           event.settings.GetAs<RootMotionScaleEventSettings>() != nullptr;
}

float WindowCollector::SnapToSection(float time) const noexcept {
    float snapped = time;
    double closest = AnimationCompositionTimeTolerance;
    for (const AnimationCompositionSection& section : composition_.sections) {
        const double gap =
            math::Abs(static_cast<double>(section.startTime) - static_cast<double>(time));
        if (gap <= closest) {
            closest = gap;
            snapped = section.startTime;
        }
    }

    return snapped;
}

Result<void> WindowCollector::Add(const ClipEvent& event, float start, float end) noexcept {
    if (!(start < end)) {
        return Result<void>::Success();
    }

    MotionWarpWindow window;
    window.start = SnapToSection(start);
    window.end = math::Min(SnapToSection(end), composition_.length);
    // 허용 오차보다 짧은 구간은 두 끝이 같은 자리로 맞춰질 수 있다.
    if (!(window.start < window.end)) {
        window.start = start;
        window.end = end;
    }

    window.warp = event.settings.GetAs<MotionWarpEventSettings>();
    window.scale =
        window.warp == nullptr ? event.settings.GetAs<RootMotionScaleEventSettings>() : nullptr;
    return out_.TryPushBack(window);
}

Result<void> WindowCollector::AddFromClip(const ClipEvent& event, float clipLength,
                                          const AnimationCompositionPlacedSegment& segment,
                                          uint32 loop) noexcept {
    // 이벤트를 뽑을 때처럼 끝은 클립의 길이를 넘지 않는다.
    const float clipEnd = math::Min(event.time + event.duration, clipLength);
    // 검증은 클립의 길이를 허용 오차만큼 넘어 시작하는 이벤트도 받는다.
    if (!(event.time < clipEnd)) {
        return Result<void>::Success();
    }

    const float first = FindAnimationCompositionSegmentPosition(segment, loop, event.time);
    const float second = FindAnimationCompositionSegmentPosition(segment, loop, clipEnd);
    const float start = math::Min(first, second);
    const float end = math::Max(first, second);
    // 세그먼트가 쓰는 범위의 바로 밖에서 끝나거나 시작하는 구간은 반올림 때문에 아주 짧게 남을 수
    // 있다. 남겨 두면 그 짧은 동안 목표까지의 거리를 다 옮긴다.
    const bool isCut = event.time < segment.clipStartTime || clipEnd > segment.clipEndTime;
    if (isCut && static_cast<double>(end) - static_cast<double>(start) <=
                     AnimationCompositionTimeTolerance) {
        return Result<void>::Success();
    }

    return Add(event, start, end);
}

Result<void> WindowCollector::CollectOwn() noexcept {
    if (!composition_.hasEventSettings) {
        return Result<void>::Success();
    }

    for (const ClipEvent& event : composition_.events) {
        if (!HasWindowSettings(event)) {
            continue;
        }

        if (auto added = Add(event, event.time, event.time + event.duration); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

Result<void> WindowCollector::CollectClips() noexcept {
    // root motion은 첫 트랙에서만 나온다.
    if (composition_.tracks.IsEmpty()) {
        return Result<void>::Success();
    }

    for (const AnimationCompositionPlacedSegment& segment : composition_.tracks[0].segments) {
        const AnimationClipData& clip = *composition_.clips[segment.clip].data;
        if (!clip.hasEventSettings) {
            continue;
        }

        // 반복을 바깥에 두면 거의 시간 차례로 모인다.
        for (uint32 loop = 0; loop < segment.loopCount; ++loop) {
            for (const ClipEvent& event : clip.events) {
                if (!HasWindowSettings(event) || !(event.duration > 0.0f)) {
                    continue;
                }

                if (auto added = AddFromClip(event, clip.playLength, segment, loop); !added) {
                    return added;
                }
            }
        }
    }

    return Result<void>::Success();
}

} // namespace motion_warp_windows

Result<void> CollectMotionWarpWindows(const AnimationCompositionData& composition,
                                      bool usesClipWindows, Array<MotionWarpWindow>& out) noexcept {
    const usize first = out.Size();
    motion_warp_windows::WindowCollector collector(composition, out);
    auto collected = collector.CollectOwn();
    if (collected && usesClipWindows) {
        collected = collector.CollectClips();
    }

    if (!collected) {
        // 줄이는 것은 실패하지 않는다.
        (void)out.TryResize(first);
        return collected;
    }

    // 같은 순간에 시작하는 구간의 차례를 지키려면 안정 정렬이어야 한다. 구간은 적고 거의 정렬되어
    // 있다.
    for (usize at = first + 1; at < out.Size(); ++at) {
        for (usize back = at; back > first && out[back].start < out[back - 1].start; --back) {
            const MotionWarpWindow moved = out[back];
            out[back] = out[back - 1];
            out[back - 1] = moved;
        }
    }

    return Result<void>::Success();
}

} // namespace rocks
