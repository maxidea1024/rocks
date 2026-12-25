#include "AnimationCompositionSegmentLoops.h"

#include <AnimationRuntime/Composition/AnimationCompositionClipPosition.h>
#include <AnimationRuntime/Composition/AnimationCompositionTrack.h>

namespace rocks {

Optional<AnimationCompositionClipPosition>
FindAnimationCompositionClip(const AnimationCompositionTrack& track, float position,
                             bool atSectionEnd) noexcept {
    if (track.segments.IsEmpty()) {
        return NullOpt;
    }

    // start에서 시작하는 것이 position에서 이미 재생되는지다. position이 float이므로 경계도 float로
    // 비교한다.
    const auto hasStarted = [position, atSectionEnd](double start) noexcept {
        const float rounded = static_cast<float>(start);
        return atSectionEnd ? rounded < position : rounded <= position;
    };

    AnimationCompositionClipPosition out;
    out.segment = static_cast<uint32>(track.segments.Size() - 1);
    while (out.segment > 0 && !hasStarted(track.segments[out.segment].start)) {
        --out.segment;
    }

    const AnimationCompositionPlacedSegment& segment = track.segments[out.segment];
    const animation_composition_detail::AnimationCompositionSegmentLoops loops(segment);
    out.loop = loops.Near(static_cast<double>(position));
    if (out.loop + 1 < segment.loopCount && hasStarted(loops.Start(out.loop + 1))) {
        ++out.loop;
    } else if (out.loop > 0 && !hasStarted(loops.Start(out.loop))) {
        --out.loop;
    }

    out.seconds = loops.ClipTime(out.loop, static_cast<double>(position));
    return out;
}

} // namespace rocks
