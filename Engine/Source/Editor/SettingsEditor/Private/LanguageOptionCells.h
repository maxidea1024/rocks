#pragma once

#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>

namespace rocks::editor {

class InspectorValueEditors;

// 설정 화면의 언어 칸이다(Docs/Design/Localization 8.4절 "LZ5e5b 구현 규칙" LZ5e5b4 — UE
// InternationalizationSettingsModelDetails의 SCulturePicker, ActiveAndNativeCultureDisplayName):
// RegionAndLanguageSettings의 editorLanguage·editorFormatCulture·previewGameLanguage 행은 후보
// 콤보이고 항목 글자는 언어 이름이다. previewGameLanguage 칸만 맨 앞에 빈 값(원문 언어) "None"
// 항목이 있다(LZ5e5c — UE CanSelectNone).

// 언어 칸 필드 공장의 등록 주인 이름이다(SettingsEditor 모듈의 다른 등록과 섞이지 않는 이름).
inline constexpr StringView LanguageCellsOwner = "SettingsEditor.LanguageCells";

// 언어 태그 value의 후보 글자를 uiCulture 언어로 out에 둔다: uiCulture로 쓴 이름과 자기 이름이
// 다르면 "{이름} [{자기 이름}]", 같으면 이름 하나다. 예: ("ko", "en") → "Korean [한국어]",
// ("en", "en") → "English". uiCulture가 pseudo면 원문 언어(en)로 짓는다. 오류: value·uiCulture가
// 태그가 아님(CultureTag::Parse 오류), CultureDisplayName·CultureNativeName 오류(pseudo value는
// InvalidArgument), 할당 실패.
Result<void> LanguageOptionLabelIn(StringView value, StringView uiCulture, String& out) noexcept;

// 지금 에디터 UI 언어로 value의 후보 글자를 out에 둔다(LanguageOptionLabelIn — UI 언어는 기본
// 텍스트 공급자 DefaultTextContextProvider의 문맥 언어, 공급자가 없으면 원문 언어). 게임 스레드
// 에서 부른다. 오류는 LanguageOptionLabelIn과 같다.
Result<void> LanguageOptionLabel(StringView value, String& out) noexcept;

// 콤보 머리에 보일 글자다(LZ19b — UE SCulturePickerCombo): UI 언어 uiCulture로 쓴 value의 이름
// 하나다. pseudo UI 언어면 원문 언어로 쓴다. 오류는 LanguageOptionLabelIn과 같다.
//
// 사용 예:
//   auto made = LanguageHeaderLabelIn("ko", "en", out);   // "Korean"
Result<void> LanguageHeaderLabelIn(StringView value, StringView uiCulture, String& out) noexcept;
// 지금 에디터 UI 언어로 쓴 머리 글자다(UI 언어를 정하는 법은 LanguageOptionLabel과 같다).
Result<void> LanguageHeaderLabel(StringView value, String& out) noexcept;

// 에디터 언어 칸의 머리 글자다: 빈 값이면 지금 쓰는 UI 언어의 이름(고르는 항목이 없는 빈 값이
// 실제로 뜻하는 언어 — pseudo 언어는 태그 그대로), 아니면 LanguageHeaderLabel이다. 오류는
// LanguageOptionLabel과 같다.
Result<void> EditorLanguageHeader(StringView value, String& out) noexcept;

// 에디터 서식 언어 칸의 머리 글자다(8.8절 LZ10d): 빈 값이면 지금 표기를 정하는 언어의 이름(OS 지역
// 서식이나 UI 언어), 아니면 LanguageHeaderLabel이다. 오류는 LanguageOptionLabel과 같다.
Result<void> EditorFormatCultureHeader(StringView value, String& out) noexcept;

// 세 언어 필드에 필드 공장을 LanguageCellsOwner로 등록한다(모듈 Startup — Shutdown은 패널을 놓은
// 뒤 UnregisterOwner). 필드마다 따로 등록한다: 실패한 필드는 Warning 하나 뒤 그 칸만 태그 후보
// 콤보이고 다른 필드는 등록된다. 오류: 마지막으로 실패한 필드의 오류(필드를 찾지 못함 NotFound,
// 그 밖은 RegisterField 오류).
//
// 수명: 공장과 칸의 labeler는 이 모듈 코드다. 세 필드는 설정 패널(SettingsEditor가 모듈 lease로
// 등록 — 셸은 등록을 놓을 때 패널 내용을 먼저 닫고 그 뒤에 lease를 놓는다)의 Inspector 보기에만
// 보이고, 모듈 Shutdown은 패널 등록을 놓은 뒤 공장을 지우므로 칸은 모듈 코드보다 먼저 사라진다.
// 이 필드를 다른 Inspector 보기에 보이면 그 보기도 모듈 lease를 쥐어야 한다.
Result<void> RegisterLanguageCells(InspectorValueEditors& editors) noexcept;

} // namespace rocks::editor
