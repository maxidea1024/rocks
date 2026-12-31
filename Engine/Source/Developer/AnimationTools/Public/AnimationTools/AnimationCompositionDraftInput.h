#pragma once

#include <Animation/Composition/AnimationComposition.h>
#include <AnimationTools/AnimationCompositionDraftClip.h>
#include <Core/Containers/Span.h>

namespace rocks {

// 컴포지션 초안이 읽는 값이다(Docs/Design/AnimationComposition 13.4.1절).
struct AnimationCompositionDraftInput {
    // AnimationComposition::clips와 같은 순서다.
    Span<const AnimationCompositionDraftClip> clips{};
    Span<const AnimationCompositionSlotTrack> slotTracks{};
    Span<const AnimationCompositionSection> sections{};
    Span<const ClipEvent> events{};
    Span<const Name> eventTracks{};
    Span<const ClipCurve> curves{};
    Name syncSlot{};
    Name timeStretchCurve{};
    // 눈금 한 프레임의 길이(초)다. 유한하고 0보다 크다.
    double frame = 0.0;
    // 섹션이 하나도 없을 때 넣을 이름이다(DefaultAnimationCompositionSectionName).
    Name defaultSection{};
};

} // namespace rocks
