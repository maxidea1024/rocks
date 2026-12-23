#pragma once

#include <Core/Text/StringBuilder.h>
#include <Core/Text/StringView.h>

// 사람이 표 계산기로 여는 CSV의 칸 쓰기다(Docs/Design/Localization 7.7절 "LZ3j 구현 규칙" — CSV
// 쓰기). 번역 CSV(text-export)와 녹음 대본(dialogue-script-export)이 같은 규칙으로 쓴다: UTF-8 BOM,
// 칸 사이 쉼표, 행 끝 CRLF, 칸 안 줄바꿈 LF, 수식 막기.
//
// 사용 예:
//   StringBuilder<512> out(allocator);
//   out.Append(TextCsvBom);
//   AppendTextCsvCell(out, "=1+1");          // '=1+1 (수식으로 읽히지 않는다)
//   out.Append(TextCsvSeparator);
//   AppendTextCsvCell(out, "Halt, there!");  // "Halt, there!"
//   out.Append(TextCsvRowEnd);
//   if (auto built = out.Status(); !built) { return built; }
namespace rocks {

// 칸 사이와 행 끝이다(Excel이 바로 여는 CRLF). 칸 안의 줄바꿈은 LF다.
inline constexpr StringView TextCsvSeparator = ",";
inline constexpr StringView TextCsvRowEnd = "\r\n";
inline constexpr StringView TextCsvLineBreak = "\n";
inline constexpr StringView TextCsvBom = "\xEF\xBB\xBF";

// value를 칸 하나로 out에 붙인다. 수식 막기(값이 `'`를 0개 이상 앞세운 뒤 `=`·`+`·`-`·`@`·탭·CR로
// 시작하면 맨 앞에 `'` 하나)를 한 뒤 Core AppendCsvField로 쓴다. 할당 실패는 out의 상태에 남는다.
ROCKS_LOCALIZATIONTOOLS_API void AppendTextCsvCell(StringBuilderBase& out,
                                                   StringView value) noexcept;

} // namespace rocks
