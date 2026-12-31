#pragma once

#include <Core/Containers/Span.h>
#include <Core/Optional.h>
#include <ToolElements/Time/TrackItem.h>

namespace rocks::editor {

class AnimationTimelineRowSource;
class AnimationTimelineView;

// 타임라인의 항목을 고르고 줄을 보이는 것이다(Docs/Design/AnimationComposition 13.14.5·13.16.6절).
// rows는 화면이 보이는 소스다. 방금 고친 것도 화면이 읽은 뒤 찾는다. UI 스레드 전용이다.

// 번호(AnimationTimelineRow::id)가 row인 줄의 지금 자리다. 접히거나 걸러져 없으면 비어 있다.
Optional<usize> FindAnimationTimelineRow(const AnimationTimelineRowSource& rows,
                                         ui::TrackItemId row) noexcept;

// items만 고르고 첫째가 보이게 옮긴다. 접거나 걸러 보이지 않는 줄에 있으면 모두 펼친다. 고르지
// 못하면 Warning이다.
//
// 사용 예:
//   SelectAnimationTimelineItems(*workspace.timeline, *workspace.rows, added.View());
void SelectAnimationTimelineItems(AnimationTimelineView& timeline, AnimationTimelineRowSource& rows,
                                  Span<const ui::TrackItemId> items) noexcept;

// 줄이 보이게 넘긴다. 접거나 걸러 보이지 않으면 모두 펼친다. 없는 줄이면 펼치기만 한다.
void ShowAnimationTimelineRow(AnimationTimelineView& timeline, AnimationTimelineRowSource& rows,
                              ui::TrackItemId row) noexcept;

} // namespace rocks::editor
