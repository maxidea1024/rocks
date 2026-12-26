#pragma once

#include "TranslationTab.h"

#include <Localization/Text.h>
#include <LocalizationTools/TextSourceState.h>
#include <LocalizationTools/TranslationWorkspace.h>

// 번역 패널이 여러 자리에서 보이는 말이다(Docs/Design/Localization 7.10절 "LZ18b 구현 규칙").
namespace rocks::editor {

// 상태의 이름이다("Translated", "Needs review" 등). 열거 밖 값은 계약 위반(Fatal)이다.
Text TranslationStateText(TextSourceState state) noexcept;

// 탭의 글자다("Untranslated (12)").
Text TranslationTabText(TranslationTab tab, usize count) noexcept;

// 저장하지 못한 까닭과 할 일이다. Written과 Unchanged는 빈 Text다.
Text TranslationWriteProblemText(TranslationWriteResult result) noexcept;

} // namespace rocks::editor
