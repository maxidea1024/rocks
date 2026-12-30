#include "AnimationCompositionSegmentLoops.h"

#include <Animation/Composition/AnimationCompositionValidation.h>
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
    // 비교한다. 섹션의 끝은 저장된 float이고 경계는 double로 더한 값이라 마지막 자리가 다를 수
    // 있다. 그래서 섹션의 끝에서는 허용 오차 안에서 시작한 것을 아직 시작하지 않은 것으로
    // 본다(7.1절).
    const auto hasStarted = [position, atSectionEnd](double start) noexcept {
        const float rounded = static_cast<float>(start);
        return atSectionEnd ? static_cast<double>(position) - static_cast<double>(rounded) >
                                  AnimationCompositionTimeTolerance
                            : rounded <= position;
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
