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
struct AnimationCompositionWorkspace;

// 트랙 화면에서 고른 것을 지금 초안(AnimationCompositionEdits::Draft)의 자리로 나눈 것이다. 다음
// Revision이나 편집까지 맞다.
struct AnimationCompositionSelection {
    explicit AnimationCompositionSelection(Allocator& allocator) noexcept
        : sections(allocator), segments(allocator), events(allocator) {
    }

    void Clear() noexcept {
        sections.Clear();
        segments.Clear();
        events.Clear();
    }

    Array<uint32> sections;
    // 줄, 시작의 순서다.
    Array<AnimationCompositionSegmentIndex> segments;
    Array<uint32> events;
};

// 사용 예:
//   AnimationCompositionSelection picked(allocator);
//   if (ReadAnimationCompositionSelection(view->Lanes(), edits, picked)) { ... }
//
// 오류: 할당 실패. 없어진 항목은 뺀다.
Result<void> ReadAnimationCompositionSelection(const ui::TrackLaneView& lanes,
                                               const AnimationCompositionEdits& edits,
                                               AnimationCompositionSelection& out) noexcept;

// 에셋을 다시 읽고 workspace의 화면에서 고른 것을 읽는다. 읽지 못하면 비어 있고 Warning이다.
// workspace는 IsReady여야 한다.
AnimationCompositionSelection
ReadAnimationCompositionSelection(const AnimationCompositionWorkspace& workspace,
                                  Allocator& allocator) noexcept;

} // namespace rocks::editor
