#pragma once

#include "TranslationTab.h"

#include <Localization/Text.h>
#include <LocalizationTools/TextSourceState.h>
#include <LocalizationTools/TranslationWorkspace.h>

// 번역 패널이 여러 자리에서 보이는 말이다(Docs/Design/Localization 7.10절 "LZ18b 구현 규칙").
namespace rocks::editor {

// 놓인 폭에서 줄을 나누라는 TextLabel::SetLayoutOptions의 인자다. 폭만 받는 SetWrapping은 폭 0에서
// 줄을 나누지 않는다.
inline constexpr bool AutoWrap = true;

// 상태의 이름이다("Translated", "Needs review" 등). 열거 밖 값은 계약 위반(Fatal)이다.
Text TranslationStateText(TextSourceState state) noexcept;

// 탭의 글자다("Untranslated (12)").
Text TranslationTabText(TranslationTab tab, usize count) noexcept;

// 저장하지 못한 까닭과 할 일이다. Written과 Unchanged는 빈 Text다.
Text TranslationWriteProblemText(TranslationWriteResult result) noexcept;

} // namespace rocks::editor
