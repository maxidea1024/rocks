#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <InputActions/InputModifier.h>
#include <InputActions/InputTrigger.h>
#include <Localization/Text.h>

namespace rocks::editor {

// 액션의 트리거와 모디파이어를 한 줄로 요약한다(Docs/Design/InputActions 9.4절 9). 액션은 다른
// 패키지의 객체라 매핑 화면이 필드 행으로 보이지 못한다. 종류 이름은 고르기 콤보와 같고, 트리거는
// 시간이나 횟수를 괄호에 적는다. 여덟 개를 넘으면 나머지는 수만 적는다. 목록이 비면 빈 Text다.
// 오류: 할당 실패.
//
// 사용 예:
//   auto summary = SummarizeInputTriggers(action.settings.triggers.View());
//   // "Hold (0.5 s), Released"
Result<Text> SummarizeInputTriggers(Span<const input::InputTrigger> triggers) noexcept;
Result<Text> SummarizeInputModifiers(Span<const input::InputModifier> modifiers) noexcept;

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
