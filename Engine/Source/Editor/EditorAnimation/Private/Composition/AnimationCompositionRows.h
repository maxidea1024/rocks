#pragma once

#include <Core/Containers/Span.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <ToolElements/Time/TrackItem.h>

namespace rocks::editor {

class AnimationCompositionEdits;
class AnimationCompositionTimingTracks;
class AnimationCompositionTracks;
class AnimationCurveTracks;
class AnimationEventTracks;
class AnimationTimelineRowSource;
class AnimationTimelineRowStack;

// 컴포지션의 소스를 위에서부터 rows에 잇는다(Docs/Design/AnimationComposition 13.16.6절). timing은
// 슬롯 줄과 이벤트 줄 사이에 있고, null이면 그 줄이 없다. 편집
// 묶음은 edits의 것이다. events와 curves도 그 edits의 것을 보여야 한다. 모두 rows보다 오래
// 산다. rows마다 한 번만 부른다. 오류: AnimationTimelineRowStack::Initialize의 것.
//
// 사용 예:
//   AnimationTimelineRowStack rows(allocator);
//   (void)ConnectAnimationCompositionRows(rows, edits, tracks, events, curves, &timing);
//   (void)view->Initialize({.source = &rows, .listener = &rows, ...});
Result<void>
ConnectAnimationCompositionRows(AnimationTimelineRowStack& rows, AnimationCompositionEdits& edits,
                                AnimationCompositionTracks& tracks, AnimationEventTracks& events,
                                AnimationCurveTracks& curves,
                                AnimationCompositionTimingTracks* timing = nullptr) noexcept;

// 항목을 종류와 관계없이 편집 하나로 지운다. 열린 묶음 안에서 부른다. 오류: 고칠 수 없음
// Unsupported, 없는 항목 NotFound, 초안의 오류. 이때 아무것도 지우지 않는다.
Result<void> RemoveAnimationCompositionItems(AnimationCompositionEdits& edits,
                                             Span<const ui::TrackItemId> items) noexcept;

// lane에 있는 슬롯 줄의 번호(AnimationCompositionEdits::TrackNumber)다. 다른 줄이면 비어 있다.
Optional<uint32> FindAnimationCompositionTrack(const AnimationTimelineRowSource& rows,
                                               usize lane) noexcept;
// lane에 있는 이벤트 트랙 줄의 번호(AnimationEventEditing::TrackNumber)다. 다른 줄이면 비어 있다.
Optional<uint32> FindAnimationCompositionEventTrack(const AnimationTimelineRowSource& rows,
                                                    usize lane) noexcept;
// lane에 있는 커브 줄의 번호(AnimationCurveEditing::CurveNumber)다. 다른 줄이면 비어 있다.
Optional<uint32> FindAnimationCompositionCurve(const AnimationTimelineRowSource& rows,
                                               usize lane) noexcept;

} // namespace rocks::editor
