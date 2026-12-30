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
class AnimationCompositionTracks;
class AnimationTimelineView;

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

// items만 고르고 첫째가 보이게 옮긴다. 접거나 걸러 보이지 않는 줄에 있으면 모두 펼친다. 방금 고친
// 것도 화면이 읽은 뒤 고른다. 고르지 못하면 Warning이다.
void SelectAnimationCompositionItems(AnimationTimelineView& timeline,
                                     AnimationCompositionTracks& tracks,
                                     Span<const ui::TrackItemId> items) noexcept;

// 슬롯 줄(초안의 자리)이 보이게 넘긴다. 접거나 걸러 보이지 않으면 모두 펼친다.
void ShowAnimationCompositionTrack(AnimationTimelineView& timeline,
                                   AnimationCompositionTracks& tracks, uint32 track) noexcept;

} // namespace rocks::editor
