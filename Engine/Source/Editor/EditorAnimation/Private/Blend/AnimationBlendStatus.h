#pragma once

#include <Animation/Blend/AnimationBlendValidation.h>
#include <Base/Types.h>
#include <Core/Containers/Span.h>

namespace rocks::editor {

// 툴바의 상태 아이콘이 보이는 것이다(Docs/Design/AnimationBlend 10.6절).
enum class AnimationBlendState : uint8 {
    Ready,
    // 표본이 없는 것 말고는 문제가 없다. 막 만든 블렌드가 붉게 보이지 않게 따로 둔다.
    Empty,
    HasIssues,
};

struct AnimationBlendStatus {
    AnimationBlendState state = AnimationBlendState::Ready;
    // HasIssues일 때 문제의 수다.
    uint32 issues = 0;

    bool operator==(const AnimationBlendStatus&) const noexcept = default;
};

// samples는 표본의 수다. 읽지 못한 에셋은 문제도 표본도 없다. 재생할 수 있다고 보이지 않게 Empty다.
inline AnimationBlendStatus SummarizeAnimationBlend(Span<const AnimationBlendDiagnostic> issues,
                                                    usize samples) noexcept {
    const bool isOnlyEmpty =
        issues.IsEmpty() ||
        (issues.Size() == 1 && issues[0].issue == AnimationBlendIssue::NoSamples);
    if (!isOnlyEmpty) {
        return {.state = AnimationBlendState::HasIssues,
                .issues = static_cast<uint32>(issues.Size())};
    }

    return {.state = samples == 0 ? AnimationBlendState::Empty : AnimationBlendState::Ready,
            .issues = 0};
}

} // namespace rocks::editor
