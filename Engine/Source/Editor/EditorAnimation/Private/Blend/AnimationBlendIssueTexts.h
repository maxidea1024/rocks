#pragma once

#include "AnimationBlendClipProblem.h"

#include <Animation/Blend/AnimationBlendValidation.h>
#include <Core/Error.h>
#include <Localization/Text.h>

// 블렌드 편집기가 보이는 까닭의 글이다(Docs/Design/AnimationBlend 10.6.1절).
namespace rocks::editor {

// 문제 하나의 글이다. 축과 표본의 번호는 화면과 같은 0부터다. None이면 빈 Text다.
//
// 사용 예:
//   Text tip = AnimationBlendIssueText(edits.Issues()[row]);
Text AnimationBlendIssueText(const AnimationBlendDiagnostic& issue) noexcept;

// 클립을 놓을 수 없는 까닭이다. None이면 빈 Text다.
Text AnimationBlendClipProblemText(AnimationBlendClipProblem problem) noexcept;

// 클립의 패키지를 열지 못했다.
Text AnimationBlendClipNotOpenedText() noexcept;

// 초안이나 에셋이 편집을 받지 않은 까닭이다. None이면 빈 Text다.
Text AnimationBlendEditErrorText(ErrorCode error) noexcept;

// 클립에서 축의 값을 재지 못한 까닭이다(AnimationBlendMeasurements::Measure). None이면 빈 Text다.
Text AnimationBlendMeasureErrorText(ErrorCode error) noexcept;

} // namespace rocks::editor
