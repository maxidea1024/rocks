#include "ArraySplice.h"
#include "CodeLineText.h"
#include "CodeLineWidths.h"

#include <Base/NumericLimits.h>
#include <ToolElements/Code/CodeDocument.h>

namespace rocks::ui {

namespace {

uint32 CellsOfLine(const CodeDocument& document, usize line, uint32 tabWidth) noexcept {
    const usize cells = CountCodeCells(document.Line(line), tabWidth);
    return cells < NumericLimits<uint32>::Max() ? static_cast<uint32>(cells)
                                                : NumericLimits<uint32>::Max();
}

} // namespace

CodeLineWidths::CodeLineWidths(Allocator& allocator, const CodeDocument& document) noexcept
    : allocator_(allocator), document_(document), cells_(allocator) {
}

void CodeLineWidths::SetTabWidth(uint32 tabWidth) noexcept {
    if (tabWidth_ != tabWidth) {
        tabWidth_ = tabWidth;
        recount_ = true;
    }
}

void CodeLineWidths::OnChanged(const CodeChange& change) noexcept {
    if (recount_) {
        return;
    }

    if (change.insertedLines != change.removedLines) {
        moved_ += cells_.Size() - (change.firstLine + change.removedLines);
        if (moved_ > SpliceMoveLimit) {
            recount_ = true;
            return;
        }
    }

    Array<uint32> counted(allocator_);
    if (!counted.TryResize(change.insertedLines) ||
        !cells_.TryEnsureCapacity(cells_.Size() - change.removedLines + change.insertedLines)) {
        recount_ = true;
        return;
    }

    for (usize i = 0; i < change.removedLines; ++i) {
        findLongest_ |= cells_[change.firstLine + i] == longest_;
    }

    for (usize i = 0; i < change.insertedLines; ++i) {
        counted[i] = CellsOfLine(document_, change.firstLine + i, tabWidth_);
        if (counted[i] >= longest_) {
            // 새 줄이 가장 길면 훑을 필요가 없다.
            longest_ = counted[i];
            findLongest_ = false;
        }
    }

    SpliceArray(cells_, change.firstLine, change.removedLines, counted.View());
}

Result<void> CodeLineWidths::Update() noexcept {
    moved_ = 0;
    if (recount_) {
        if (auto sized = cells_.TryResize(document_.LineCount()); !sized) {
            return sized;
        }

        for (usize i = 0; i < cells_.Size(); ++i) {
            cells_[i] = CellsOfLine(document_, i, tabWidth_);
        }

        recount_ = false;
        findLongest_ = true;
    }

    if (findLongest_) {
        longest_ = 0;
        for (const uint32 cells : cells_) {
            longest_ = cells > longest_ ? cells : longest_;
        }

        findLongest_ = false;
    }

    return Result<void>::Success();
}

usize CodeLineWidths::Longest() const noexcept {
    return longest_;
}

} // namespace rocks::ui
