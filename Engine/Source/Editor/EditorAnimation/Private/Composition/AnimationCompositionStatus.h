#pragma once

#include "AnimationCompositionProblem.h"

#include <Animation/Composition/AnimationCompositionValidation.h>
#include <Base/Types.h>
#include <Core/Containers/Span.h>

namespace rocks::editor {

// 툴바의 상태 아이콘이 보이는 것이다(Docs/Design/AnimationComposition 13.14.9절).
enum class AnimationCompositionState : uint8 {
    Ready,
    // 재생할 수 있지만 알릴 것이 있다(길이가 다른 줄, 눈금에 맞지 않는 frame rate, 부모가 쓰지 않는
    // 바꾸기).
    Notice,
    // 세그먼트가 없는 것 말고는 문제가 없다. 막 만든 컴포지션이 붉게 보이지 않게 따로 둔다.
    Empty,
    HasIssues,
};

struct AnimationCompositionStatus {
    AnimationCompositionState state = AnimationCompositionState::Ready;
    // HasIssues일 때 문제의 수다.
    uint32 issues = 0;

    bool operator==(const AnimationCompositionStatus&) const noexcept = default;
};

// segments는 모든 줄의 세그먼트의 수이고 hasNotice는 노란 알림이 있는지다. 읽지 못한 에셋은 문제도
// 세그먼트도 없다. 재생할 수 있다고 보이지 않게 Empty다.
inline AnimationCompositionStatus
SummarizeAnimationComposition(Span<const AnimationCompositionProblem> problems, usize segments,
                              bool hasNotice) noexcept {
    const bool isOnlyEmpty =
        problems.IsEmpty() || (segments == 0 && problems.Size() == 1 &&
                               problems[0].diagnostic.issue == AnimationCompositionIssue::Length);
    if (!isOnlyEmpty) {
        return {.state = AnimationCompositionState::HasIssues,
                .issues = static_cast<uint32>(problems.Size())};
    }

    return {.state = segments == 0 ? AnimationCompositionState::Empty
                     : hasNotice   ? AnimationCompositionState::Notice
                                   : AnimationCompositionState::Ready,
            .issues = 0};
}

class AnimationCompositionEdits;

// edits가 지금 보이는 값의 상태다. 다음 Revision이나 편집까지의 값이다.
AnimationCompositionStatus
SummarizeAnimationComposition(const AnimationCompositionEdits& edits) noexcept;

} // namespace rocks::editor
