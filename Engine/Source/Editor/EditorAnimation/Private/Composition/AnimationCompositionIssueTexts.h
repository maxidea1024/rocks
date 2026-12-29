#pragma once

#include "../AnimationClipProblem.h"

#include <Animation/Composition/AnimationCompositionValidation.h>
#include <Core/Error.h>
#include <Localization/Text.h>

// 컴포지션 편집기가 보이는 까닭의 글이다(Docs/Design/AnimationComposition 13.6, 13.8.3절).
namespace rocks::editor {

// 문제 하나의 글이다. 줄과 항목의 번호는 적지 않는다. 문제가 있는 자리에 보이거나, 목록에서 누르면
// 그 자리로 가기 때문이다. None이면 빈 Text다.
//
// 사용 예:
//   if (const auto* issue = edits.FindSectionIssue(section)) {
//       item.iconToolTip = AnimationCompositionIssueText(*issue);
//   }
Text AnimationCompositionIssueText(const AnimationCompositionDiagnostic& issue) noexcept;

// 클립을 놓을 수 없는 까닭이다. None이면 빈 Text다.
Text AnimationCompositionClipProblemText(AnimationClipProblem problem) noexcept;

// 클립의 패키지를 열지 못했다.
Text AnimationCompositionClipNotOpenedText() noexcept;
// 클립의 길이가 0이다.
Text AnimationCompositionEmptyClipText() noexcept;

// 초안이나 에셋이 편집을 받지 않은 까닭이다. None이면 빈 Text다.
Text AnimationCompositionEditErrorText(ErrorCode error) noexcept;

// ---- 문제가 아닌 알림 ----

// 다른 줄보다 먼저 끝나는 줄이다.
Text AnimationCompositionShortTrackText() noexcept;
// 클립들의 frame rate가 눈금에 맞지 않는다.
Text AnimationCompositionFrameRateText() noexcept;

} // namespace rocks::editor
