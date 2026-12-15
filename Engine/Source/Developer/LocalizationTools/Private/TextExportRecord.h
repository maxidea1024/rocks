#pragma once

#include <Core/Text/StringView.h>
#include <TextCatalog/CatalogFiles.h>

// 내보내기 기록(`<루트>/Content/Localization/<언어>/Exports/<id>.json5`)의 형식이다(Docs/Design/
// Localization 7.7절 "LZ3j 구현 규칙" — 내보내기 기록). text-export가 쓰고 text-import가 읽는다.
// 모듈 안에서만 쓴다.
namespace rocks {

inline constexpr StringView TextExportRecordFolder = "Exports";
inline constexpr StringView TextExportFormatField = "format";
inline constexpr StringView TextExportCultureField = "culture";
inline constexpr StringView TextExportIdField = "id";
inline constexpr StringView TextExportDateField = "date";
inline constexpr StringView TextExportTextsField = "texts";
inline constexpr StringView TextExportRevisionField = "sourceRevision";
inline constexpr StringView TextExportTranslationField = "translation";
inline constexpr int64 TextExportRecordFormat = 1;

// 기록 파일의 크기 상한이다(언어 파일과 같다 — 넘으면 읽지 않는다).
inline constexpr usize TextExportRecordMaxBytes = MaxTextCatalogFileBytes;

// id의 날짜 자리 수(`YYYYMMDD`)와 구분자다(`<YYYYMMDD>-<8 hex>`).
inline constexpr usize TextExportIdDateChars = 8;
inline constexpr char TextExportIdSeparator = '-';

// id 꼴(`<8 숫자>-<소문자 16진수 8자>`)인지다. 날짜가 달력에 있는지는 보지 않는다(파일 이름의
// 열쇠일 뿐이다).
//
// 사용 예:
//   IsTextExportId("20261215-9c2e41f0");  // 참
bool IsTextExportId(StringView id) noexcept;

} // namespace rocks
