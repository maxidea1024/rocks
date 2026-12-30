#pragma once

#include <Animation/Composition/AnimationCompositionSection.h>
#include <Animation/Composition/AnimationCompositionSlotTrack.h>
#include <AnimationRuntime/Composition/AnimationCompositionTimingClip.h>

namespace rocks {

// 타이밍을 구할 컴포지션이다(Docs/Design/AnimationComposition 13.16.5절). 에셋이 아니라 편집하는
// 값을 준다. 부르는 동안만 산다.
struct AnimationCompositionTimingSource {
    // 세그먼트의 clip이 가리키는 순서다.
    Span<const AnimationCompositionTimingClip> clips{};
    Span<const AnimationCompositionSlotTrack> slotTracks{};
    Span<const AnimationCompositionSection> sections{};
    // 컴포지션 자체의 이벤트다.
    Span<const ClipEvent> events{};
};

} // namespace rocks
