#pragma once

#include <Core/Text/StringView.h>

// 번역 XLIFF 1.2 파일에서 도구가 쓰고 읽는 표기다(Docs/Design/Localization 7.7절 "LZ3j 구현 규칙" —
// XLIFF 쓰기, XLIFF 읽기). text-export가 쓰고 text-import가 읽는다. 모듈 안에서만 쓴다.
namespace rocks {

// 네임스페이스와 판이다. Rocks 확장 속성(`rocks:state`·`rocks:base`·`rocks:export-id`)은 Rocks
// 네임스페이스에 둔다.
inline constexpr StringView TextXliffNamespace = "urn:oasis:names:tc:xliff:document:1.2";
inline constexpr StringView TextXliffRocksNamespace = "urn:rocks:localization";
inline constexpr StringView TextXliffVersion = "1.2";
inline constexpr StringView TextXliffRocksPrefix = "rocks";

// 요소 이름이다(지역 이름).
inline constexpr StringView TextXliffRootElement = "xliff";
inline constexpr StringView TextXliffFileElement = "file";
inline constexpr StringView TextXliffHeaderElement = "header";
inline constexpr StringView TextXliffToolElement = "tool";
inline constexpr StringView TextXliffBodyElement = "body";
inline constexpr StringView TextXliffGroupElement = "group";
inline constexpr StringView TextXliffUnitElement = "trans-unit";
inline constexpr StringView TextXliffSourceElement = "source";
inline constexpr StringView TextXliffTargetElement = "target";
inline constexpr StringView TextXliffNoteElement = "note";
inline constexpr StringView TextXliffContextGroupElement = "context-group";
inline constexpr StringView TextXliffContextElement = "context";
inline constexpr StringView TextXliffAltTransElement = "alt-trans";
inline constexpr StringView TextXliffMarkElement = "mrk";

// 속성 이름이다(지역 이름 — export-id·state·base는 Rocks 네임스페이스, 나머지는 네임스페이스 없음).
inline constexpr StringView TextXliffVersionAttribute = "version";
inline constexpr StringView TextXliffOriginalAttribute = "original";
inline constexpr StringView TextXliffDatatypeAttribute = "datatype";
inline constexpr StringView TextXliffSourceLanguageAttribute = "source-language";
inline constexpr StringView TextXliffTargetLanguageAttribute = "target-language";
inline constexpr StringView TextXliffExportIdAttribute = "export-id";
inline constexpr StringView TextXliffToolIdAttribute = "tool-id";
inline constexpr StringView TextXliffToolNameAttribute = "tool-name";
inline constexpr StringView TextXliffIdAttribute = "id";
inline constexpr StringView TextXliffResnameAttribute = "resname";
inline constexpr StringView TextXliffSpaceAttribute = "space";
inline constexpr StringView TextXliffMaxWidthAttribute = "maxwidth";
inline constexpr StringView TextXliffSizeUnitAttribute = "size-unit";
inline constexpr StringView TextXliffRocksStateAttribute = "state";
inline constexpr StringView TextXliffRocksBaseAttribute = "base";
inline constexpr StringView TextXliffStateAttribute = "state";
inline constexpr StringView TextXliffFromAttribute = "from";
inline constexpr StringView TextXliffPurposeAttribute = "purpose";
inline constexpr StringView TextXliffContextTypeAttribute = "context-type";
inline constexpr StringView TextXliffAltTransTypeAttribute = "alttranstype";

// 속성 값이다.
inline constexpr StringView TextXliffOriginal = "Rocks";
inline constexpr StringView TextXliffDatatype = "plaintext";
inline constexpr StringView TextXliffToolId = "rocks-text-export";
inline constexpr StringView TextXliffToolName = "Rocks text-export";
inline constexpr StringView TextXliffSpacePreserve = "preserve";
inline constexpr StringView TextXliffSizeUnitChar = "char";
inline constexpr StringView TextXliffLocationPurpose = "location";
inline constexpr StringView TextXliffSourceFileContext = "sourcefile";
inline constexpr StringView TextXliffLineNumberContext = "linenumber";
inline constexpr StringView TextXliffPreviousVersion = "previous-version";

// 메모(`<note from="…">`)의 출처다: 개발자 메모, 인자 선언(`<이름>: number|text`를 LF로 잇는다),
// 항목 검사 발견(`error: `·`warning: ` 뒤 메시지).
inline constexpr StringView TextXliffDeveloperNote = "developer";
inline constexpr StringView TextXliffArgumentsNote = "rocks-args";
inline constexpr StringView TextXliffCheckNote = "rocks-check";

// `<target state>` 값(XLIFF 1.2 state-type)이다. 내보내기는 translated·final·needs-review-
// translation만 쓰고, 가져오기는 translated·signed-off·final을 검토된 번역으로 받는다.
inline constexpr StringView TextXliffTranslatedState = "translated";
inline constexpr StringView TextXliffSignedOffState = "signed-off";
inline constexpr StringView TextXliffFinalState = "final";
inline constexpr StringView TextXliffNeedsReviewState = "needs-review-translation";

// XLIFF 1.2가 정한 state 값 전부다(그 밖은 `x-` 확장만 받는다).
inline constexpr StringView TextXliffStates[] = {
    "final",
    "needs-adaptation",
    "needs-l10n",
    "needs-review-adaptation",
    "needs-review-l10n",
    "needs-review-translation",
    "needs-translation",
    "new",
    "signed-off",
    "translated",
};

// state 확장 값의 머리다(스키마 꼴 `x-[^\s]+` — 뒤에 공백 아닌 글자가 하나 이상).
inline constexpr StringView TextXliffStateExtensionPrefix = "x-";

// XML 공백 문자(XSD `\s`)다.
inline constexpr StringView TextXliffWhitespace = " \t\n\r";

// `<group>` 머리에 올 수 있는 XLIFF 메타 요소다(번역 내용이 아니다 — 가져오기는 넘어간다).
inline constexpr StringView TextXliffGroupMetaElements[] = {
    "context-group",
    "count-group",
    "note",
    "prop-group",
};

} // namespace rocks
