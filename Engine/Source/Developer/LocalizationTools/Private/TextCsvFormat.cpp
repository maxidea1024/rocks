#include "TextCsvFormat.h"

#include <Core/Text/Csv.h>

namespace rocks {

namespace {

constexpr char CsvFormatApostrophe = '\'';
constexpr StringView CsvFormatApostropheText = "'";

// 표 계산기가 수식으로 읽는 첫 글자다(OWASP CSV injection).
constexpr StringView CsvFormatFormulaStarts = "=+-@\t\r";

// value가 `'`를 0개 이상 앞세운 뒤 수식 글자로 시작하면 그 앞의 `'` 수다. 아니면 IndexNone이다.
usize CsvFormatFormulaAt(StringView value) noexcept {
    usize at = 0;
    while (at < value.ByteCount() && value.Data()[at] == CsvFormatApostrophe) {
        ++at;
    }

    if (at == value.ByteCount()) {
        return IndexNone;
    }

    for (const char start : CsvFormatFormulaStarts) {
        if (value.Data()[at] == start) {
            return at;
        }
    }

    return IndexNone;
}

} // namespace

void AppendTextCsvCell(StringBuilderBase& out, StringView value) noexcept {
    const StringView guard =
        CsvFormatFormulaAt(value) == IndexNone ? StringView() : CsvFormatApostropheText;
    AppendCsvField(out, guard, value);
}

StringView TextCsvCellValue(StringView cell) noexcept {
    const usize at = CsvFormatFormulaAt(cell);
    if (at == IndexNone || at == 0) {
        return cell;
    }

    const usize kept = CsvFormatApostropheText.ByteCount();
    return cell.SliceBytes(kept, cell.ByteCount() - kept);
}

} // namespace rocks
