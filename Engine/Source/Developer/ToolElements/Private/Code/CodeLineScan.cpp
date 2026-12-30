#include "CodeLineScan.h"

namespace rocks::ui {

CodeLeading MeasureLeading(StringView line, uint32 tabWidth) noexcept {
    CodeLeading leading;
    for (; leading.bytes < line.ByteCount(); ++leading.bytes) {
        const char byte = line.Data()[leading.bytes];
        if (byte == '\t') {
            leading.cells += tabWidth - leading.cells % tabWidth;
        } else if (byte == ' ') {
            ++leading.cells;
        } else {
            break;
        }
    }

    return leading;
}

usize LeadingColumnAt(StringView line, usize cells, uint32 tabWidth) noexcept {
    usize column = 0;
    usize passed = 0;
    while (column < line.ByteCount()) {
        const char byte = line.Data()[column];
        const usize step = byte == '\t' ? tabWidth - passed % tabWidth : 1;
        if ((byte != '\t' && byte != ' ') || passed + step > cells) {
            break;
        }

        passed += step;
        ++column;
    }

    return column;
}

usize SelectedLinesEnd(const CodeRange& range) noexcept {
    const bool several = range.begin.line != range.end.line;
    return several && range.end.column == 0 ? range.end.line : range.end.line + 1;
}

char ClosingBracket(char32_t open) noexcept {
    switch (open) {
    case U'(':
        return ')';
    case U'[':
        return ']';
    case U'{':
        return '}';
    default:
        return 0;
    }
}

bool IsClosingBracket(char32_t point) noexcept {
    return point == U')' || point == U']' || point == U'}';
}

} // namespace rocks::ui
