#pragma once

#include <Core/Text/StringView.h>

namespace rocks::editor {

// 번역 패널의 모듈 이름과 패널 id다. 메뉴 항목의 이름도 패널 id다.
inline constexpr StringView TranslationEditorModuleName = "TranslationEditor";
inline constexpr StringView TranslationPanelId = "TranslationEditor.Translations";
// Tools 메뉴의 묶음이다.
inline constexpr StringView TranslationToolsSection = "Localization";

} // namespace rocks::editor
