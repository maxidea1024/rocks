#include "CodeLineText.h"

#include <Core/Text/StringBuilder.h>

namespace rocks::ui {

namespace {

constexpr uint8 FirstPrintableByte = 0x20;
constexpr uint8 DeleteByte = 0x7F;
constexpr StringView ControlReplacement = "\xEF\xBF\xBD";

struct CodePointRangeEntry {
    char32_t first;
    char32_t last;
};

// 폭이 없는 글자다(결합 문자, 한글 중성·종성 자모, 너비 없는 공백, 변형 선택자, 피부색).
constexpr CodePointRangeEntry ZeroCellRanges[] = {
    {0x0300, 0x036F}, {0x1160, 0x11FF}, {0x200B, 0x200F},   {0x20D0, 0x20FF},
    {0xFE00, 0xFE0F}, {0xFE20, 0xFE2F}, {0x1F3FB, 0x1F3FF}, {0xE0100, 0xE01EF}};
// 두 칸을 차지하는 글자다(한중일 글자와 이모지 — UAX #11 Wide·Fullwidth를 덩어리로 묶었다).
constexpr CodePointRangeEntry WideCellRanges[] = {
    {0x1100, 0x115F},   {0x2E80, 0x303E},   {0x3041, 0x4DBF},   {0x4E00, 0xA4CF},  {0xA960, 0xA97F},
    {0xAC00, 0xD7A3},   {0xF900, 0xFAFF},   {0xFE30, 0xFE6F},   {0xFF00, 0xFF60},  {0xFFE0, 0xFFE6},
    {0x1F300, 0x1F64F}, {0x1F680, 0x1F6FF}, {0x1F900, 0x1F9FF}, {0x20000, 0x3FFFD}};

template <usize Count>
bool IsInRanges(const CodePointRangeEntry (&ranges)[Count], char32_t point) noexcept {
    for (const CodePointRangeEntry& range : ranges) {
        if (point >= range.first && point <= range.last) {
            return true;
        }
    }

    return false;
}

usize CellsOf(char32_t point) noexcept {
    if (point < ZeroCellRanges[0].first) {
        return 1;
    }

    if (IsInRanges(ZeroCellRanges, point)) {
        return 0;
    }

    return IsInRanges(WideCellRanges, point) ? 2 : 1;
}

usize TabCells(usize cells, uint32 tabWidth) noexcept {
    return tabWidth - cells % tabWidth;
}

} // namespace

usize CountCodeCells(StringView line, uint32 tabWidth) noexcept {
    const auto points = line.TryCodePoints();
    if (!points) {
        return line.ByteCount();
    }

    usize cells = 0;
    for (const char32_t point : points.Value()) {
        cells += point == '\t' ? TabCells(cells, tabWidth) : CellsOf(point);
    }

    return cells;
}

CodeLineText::CodeLineText(Allocator& allocator) noexcept : shown_(allocator), swaps_(allocator) {
}

Result<void> CodeLineText::Assign(StringView line, uint32 tabWidth) noexcept {
    shown_.Clear();
    swaps_.Clear();
    columns_ = line.ByteCount();
    const auto append = [&]() noexcept -> Result<void> {
        // [plain, i)는 아직 옮기지 않은 그대로 보일 글자다.
        usize plain = 0;
        usize cells = 0;
        for (usize i = 0; i < line.ByteCount(); ++i) {
            const uint8 byte = static_cast<uint8>(line.Data()[i]);
            if (byte >= FirstPrintableByte && byte != DeleteByte) {
                continue;
            }

            const StringView before = line.SliceBytes(plain, i - plain);
            cells += CountCodeCells(before, tabWidth);
            plain = i + 1;
            if (auto added = shown_.TryAppend(before); !added) {
                return added;
            }

            const usize shown = shown_.ByteCount();
            const usize spaces = byte == '\t' ? TabCells(cells, tabWidth) : 0;
            cells += spaces == 0 ? 1 : spaces;
            // 붙여 넣은 줄바꿈(조합 중에만 있다)은 공백 하나로 보인다.
            const StringView single = byte == '\n' ? StringView(" ") : ControlReplacement;
            Result<void> added = spaces == 0 ? shown_.TryAppend(single) : Result<void>::Success();
            for (usize space = 0; added && space < spaces; ++space) {
                added = shown_.TryAppend(" ");
            }

            if (added) {
                added = swaps_.TryPushBack({i, shown, shown_.ByteCount() - shown});
            }

            if (!added) {
                return added;
            }
        }

        return shown_.TryAppend(line.SliceBytes(plain, line.ByteCount() - plain));
    };
    auto done = append();
    if (!done) {
        shown_.Clear();
        swaps_.Clear();
        columns_ = 0;
    }

    return done;
}

StringView CodeLineText::Shown() const noexcept {
    return shown_.View();
}

usize CodeLineText::ColumnCount() const noexcept {
    return columns_;
}

usize CodeLineText::ToShown(usize column) const noexcept {
    usize shown = column < columns_ ? column : columns_;
    for (const Swap& swap : swaps_) {
        if (swap.column >= column) {
            break;
        }

        // 바꾼 글자 바로 뒤의 자리에서 다시 센다.
        shown = swap.shown + swap.shownBytes + (column - swap.column - 1);
    }

    return shown < shown_.ByteCount() ? shown : shown_.ByteCount();
}

usize CodeLineText::ToColumn(usize shown) const noexcept {
    usize column = shown;
    for (const Swap& swap : swaps_) {
        if (swap.shown >= shown) {
            break;
        }

        const usize inside = shown - swap.shown;
        if (inside < swap.shownBytes) {
            return inside * 2 < swap.shownBytes ? swap.column : swap.column + 1;
        }

        column = swap.column + 1 + (inside - swap.shownBytes);
    }

    return column < columns_ ? column : columns_;
}

} // namespace rocks::ui
