#pragma once

#include <Core/Text/StringView.h>
#include <LocalizationTools/TextCsvCell.h>

// 번역 CSV에서 도구가 쓰고 읽는 표기다(Docs/Design/Localization 7.7절 "LZ3j 구현 규칙" — CSV 쓰기,
// CSV 읽기). text-export가 쓰고 text-import가 읽는다. 모듈 안에서만 쓴다. 칸 쓰기와 구분자는
// LocalizationTools/TextCsvCell.h다.
namespace rocks {

// 열이다(값 차례가 내보내는 머리 행의 차례다).
enum class TextCsvColumn : uint8 {
    Key,
    Area,
    Source,
    Translation,
    State,
    Note,
    Args,
    MaxChars,
    Used,
    PreviousSource,
    Base
};

inline constexpr usize TextCsvColumnCount = 11;

static_assert(static_cast<usize>(TextCsvColumn::Base) + 1 == TextCsvColumnCount,
              "TextCsvColumnCount counts every TextCsvColumn");

// 열 이름이다(TextCsvColumn 값 차례).
inline constexpr StringView TextCsvColumnNames[] = {
    "key",  "area",     "source", "translation",    "state", "note",
    "args", "maxChars", "used",   "previousSource", "base",
};

static_assert(sizeof(TextCsvColumnNames) / sizeof(TextCsvColumnNames[0]) == TextCsvColumnCount,
              "every CSV column has a name");

// 주석 행(첫 칸이 `#`로 시작)과 가져오기가 보는 주석 이름이다(`# Language: ko`,
// `# X-Rocks-Export-Id: <id>`).
inline constexpr StringView TextCsvCommentMark = "#";
inline constexpr StringView TextCsvCommentPrefix = "# ";
inline constexpr StringView TextCsvNameEnd = ": ";
inline constexpr StringView TextCsvLanguageName = "Language";
inline constexpr StringView TextCsvExportIdName = "X-Rocks-Export-Id";

// 읽은 칸의 값이다(수식 막기를 되돌린다): `'`가 하나 이상 앞서고 그 뒤가 위 글자면 맨 앞 `'` 하나를
// 뗀 값, 아니면 그대로다. AppendTextCsvCell과 짝이다. 표 계산기가 표시용 `'`를 떼어 저장한 값도
// 원래 값이 `'`로 시작하지 않았으면 같은 결과다. 한계: 원래 `'`로 시작하는 값(`'=x`, `'quoted'`)은
// 맨 앞 `'`를 숨기거나 떼는 도구를 거치면 `'` 하나를 잃는다(원문 칸이면 판정 8이 거부한다).
StringView TextCsvCellValue(StringView cell) noexcept;

} // namespace rocks
