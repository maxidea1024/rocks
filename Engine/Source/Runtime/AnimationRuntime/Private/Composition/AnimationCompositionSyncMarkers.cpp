#include "AnimationCompositionReader.h"
#include "AnimationCompositionSegmentLoops.h"

#include <Core/Math/MathUtility.h>

// 컴포지션이 동기 그룹을 이끌 때 쓰는 마커다(Docs/Design/AnimationGraph 18.9절).
namespace rocks::animation_composition_detail {
namespace {

// 쓰는 범위의 양 끝에 놓인 마커도 넣는다. 이어진 두 반복이 같은 순간에 같은 이름을 두 번 내면 쓰는
// 쪽이 하나로 본다.
bool IsInSegment(const AnimationCompositionPlacedSegment& segment, float time) noexcept {
    return time >= segment.clipStartTime && time <= segment.clipEndTime;
}

// 반복 하나의 마커를 재생하는 순서로 더한다.
Result<void> AppendLoop(const AnimationCompositionPlacedSegment& segment, uint32 loop,
                        Span<const ClipSyncMarker> markers, float length,
                        Array<ClipSyncMarker>& out) noexcept {
    const AnimationCompositionSegmentLoops loops(segment);
    const bool isReversed = segment.rate < 0.0;
    for (usize at = 0; at < markers.Size(); ++at) {
        const ClipSyncMarker& marker = markers[isReversed ? markers.Size() - 1 - at : at];
        if (!IsInSegment(segment, marker.time)) {
            continue;
        }

        if (out.Size() == MaxAnimationCompositionSyncMarkers) {
            return Result<void>::Failure(ErrorCode::CapacityExceeded);
        }

        // 타임라인의 자리는 float로 반올림한 것끼리도 순서가 같다.
        ClipSyncMarker placed;
        placed.name = marker.name;
        placed.time =
            math::Clamp(static_cast<float>(loops.Position(loop, static_cast<double>(marker.time))),
                        0.0f, length);
        if (auto pushed = out.TryPushBack(placed); !pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
}

} // namespace

Result<void> CollectAnimationCompositionSyncMarkers(const AnimationCompositionTrack& track,
                                                    Span<const SharedAnimationClip> clips,
                                                    float length,
                                                    Array<ClipSyncMarker>& out) noexcept {
    for (const AnimationCompositionPlacedSegment& segment : track.segments) {
        const Span<const ClipSyncMarker> markers = clips[segment.clip].data->syncMarkers.View();
        bool hasMarkers = false;
        for (const ClipSyncMarker& marker : markers) {
            hasMarkers = hasMarkers || IsInSegment(segment, marker.time);
        }

        // 마커가 없으면 많은 반복을 돌지 않는다.
        for (uint32 loop = 0; hasMarkers && loop < segment.loopCount; ++loop) {
            if (auto added = AppendLoop(segment, loop, markers, length, out); !added) {
                return added;
            }
        }
    }

    return Result<void>::Success();
}

} // namespace rocks::animation_composition_detail
