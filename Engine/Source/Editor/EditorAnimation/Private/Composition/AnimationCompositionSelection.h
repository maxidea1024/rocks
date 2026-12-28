#pragma once

#include <AnimationTools/AnimationCompositionSegmentIndex.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <ToolElements/Time/TrackItem.h>

namespace rocks::ui {

class TrackLaneView;

} // namespace rocks::ui

namespace rocks::editor {

class AnimationCompositionEdits;

// 트랙 화면에서 고른 것을 지금 초안(AnimationCompositionEdits::Draft)의 자리로 나눈 것이다. 다음
// Revision이나 편집까지 맞다.
struct AnimationCompositionSelection {
    explicit AnimationCompositionSelection(Allocator& allocator) noexcept
        : sections(allocator), segments(allocator) {
    }

    Array<uint32> sections;
    // 줄, 시작의 순서다.
    Array<AnimationCompositionSegmentIndex> segments;
};

// 사용 예:
//   AnimationCompositionSelection picked(allocator);
//   if (ReadAnimationCompositionSelection(view->Lanes(), edits, picked)) { ... }
//
// 오류: 할당 실패. 없어진 항목은 뺀다.
Result<void> ReadAnimationCompositionSelection(const ui::TrackLaneView& lanes,
                                               const AnimationCompositionEdits& edits,
                                               AnimationCompositionSelection& out) noexcept;

} // namespace rocks::editor
