#include "CodeLineLabels.h"
#include "CodeLineWidths.h"

#include <ToolElements/Code/CodeView.h>

#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <UiFramework/Application/UiTimer.h>
#include <UiFramework/Text/TextLabel.h>
#include <UiFramework/Text/TextShaper.h>
#include <UiFramework/Text/WordAt.h>

// 편집과 caret 이동이다(Docs/Design/UiToolkit 53.13.4절).
namespace rocks::ui {

namespace {

constexpr LogCategory LogCodeEdit{"ToolElements.Code"};

} // namespace

Result<void> CodeView::ReplaceMany(Span<const CodeReplacement> replacements,
                                   const CodeSelection& after) noexcept {
    if (!labels_) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    AbandonComposition();
    if (replacements.IsEmpty()) {
        return Result<void>::Success();
    }

    if (auto replaced = document_.ReplaceMany(replacements, selection_, after); !replaced) {
        return replaced;
    }

    goalX_.Reset();
    SetSelectionTo(after, true);
    NotifyChanged();
    return Result<void>::Success();
}

bool CodeView::Undo() noexcept {
    return RestoreHistory(false);
}

bool CodeView::Redo() noexcept {
    return RestoreHistory(true);
}

bool CodeView::RestoreHistory(bool redo) noexcept {
    // 조합 중에는 하지 않는다(UE Undo).
    if (!labels_ || readOnly_ || composing_ ||
        !(redo ? document_.CanRedo() : document_.CanUndo())) {
        return false;
    }

    auto restored = redo ? document_.Redo() : document_.Undo();
    if (!restored) {
        Log::Error(LogCodeEdit, "The code edit could not be {Action}: {Error}",
                   redo ? StringView("redone") : StringView("undone"),
                   ErrorCodeName(restored.Error()));
        return false;
    }

    goalX_.Reset();
    SetSelectionTo(restored.Value(), true);
    NotifyChanged();
    return true;
}

void CodeView::NotifyChanged() noexcept {
    textChanged_.ExecuteIfBound();
}

void CodeView::ReplaceRange(const CodeRange& range, StringView text, CodeEditKind kind) noexcept {
    if (readOnly_ || composing_ || (range.IsEmpty() && text.IsEmpty())) {
        return;
    }

    auto replaced = document_.Replace(range, text, selection_, kind);
    if (!replaced) {
        Log::Error(LogCodeEdit, "The code edit was not applied: {Error}",
                   ErrorCodeName(replaced.Error()));
        return;
    }

    goalX_.Reset();
    const CodeSelection after = CodeSelection::At(Snap(replaced.Value()));
    document_.SetLastSelection(after);
    SetSelectionTo(after, true);
    NotifyChanged();
}

void CodeView::ReplaceSelection(StringView text, CodeEditKind kind) noexcept {
    ReplaceRange(selection_.Range(), text, kind);
}

void CodeView::CopySelection(bool cut) noexcept {
    if (selection_.IsEmpty() || composing_ || (cut && readOnly_) || !platform_.writeClipboardText) {
        return;
    }

    String text(allocator_);
    if (document_.CopyRange(selection_.Range(), text) &&
        platform_.writeClipboardText(text.View()) && cut) {
        ReplaceSelection({}, CodeEditKind::Separate);
    }
}

void CodeView::PasteClipboard() noexcept {
    if (readOnly_ || !platform_.readClipboardText) {
        return;
    }

    String text(allocator_);
    if (platform_.readClipboardText(text) && !text.IsEmpty()) {
        ReplaceSelection(text.View(), CodeEditKind::Separate);
    }
}

void CodeView::SelectAll() noexcept {
    document_.BreakMerge();
    goalX_.Reset();
    SetSelectionTo({{}, document_.End()}, false);
}

void CodeView::DeleteBackward(bool word) noexcept {
    if (!selection_.IsEmpty()) {
        ReplaceSelection({}, CodeEditKind::Separate);
        return;
    }

    const CodePosition caret = selection_.caret;
    const CodePosition begin = word ? WordStop(caret, false) : Adjacent(caret, false);
    ReplaceRange({begin, caret}, {}, word ? CodeEditKind::Separate : CodeEditKind::Erasing);
}

void CodeView::DeleteForward(bool word) noexcept {
    if (!selection_.IsEmpty()) {
        ReplaceSelection({}, CodeEditKind::Separate);
        return;
    }

    const CodePosition caret = selection_.caret;
    const CodePosition end = word ? WordStop(caret, true) : Adjacent(caret, true);
    ReplaceRange({caret, end}, {}, word ? CodeEditKind::Separate : CodeEditKind::Erasing);
}

void CodeView::SetSelectionTo(const CodeSelection& selection, bool follow) noexcept {
    selection_ = {document_.Clamp(selection.anchor), document_.Clamp(selection.caret)};
    followCaret_ = followCaret_ || follow;
    centerCaret_ = false;
    blink_.Restart(*this, focused_);
    Refresh();
    NotifySearchChanged();
}

void CodeView::MoveCaret(CodePosition position, bool extend) noexcept {
    document_.BreakMerge();
    goalX_.Reset();
    position = Snap(document_.Clamp(position));
    SetSelectionTo({extend ? selection_.anchor : position, position}, true);
}

void CodeView::MoveLines(int64 lines, bool extend) noexcept {
    const CodePosition caret = selection_.caret;
    float goal = 0;
    if (goalX_) {
        goal = *goalX_;
    } else if (const CodeLineLabel* item = LineLabel(caret.line)) {
        goal = item->XOf(caret.column);
    }

    const int64 last = static_cast<int64>(document_.LineCount()) - 1;
    const auto line =
        static_cast<usize>(math::Clamp(static_cast<int64>(caret.line) + lines, int64{0}, last));
    const CodeLineLabel* target = LineLabel(line);
    MoveCaret({line, target ? target->ColumnAt(goal) : 0}, extend);
    goalX_ = goal;
}

void CodeView::MovePage(bool down, bool extend) noexcept {
    if (lineHeight_ <= 0) {
        return;
    }

    // 화면도 같은 줄 수만큼 옮겨 caret이 화면의 같은 높이에 남는다.
    const int64 rows =
        math::Max(int64{1}, static_cast<int64>(math::Floor(viewSize_.y / lineHeight_)));
    const int64 lines = down ? rows : -rows;
    SetScrollTop(scrollTop_ + static_cast<double>(lines) * lineHeight_);
    MoveLines(lines, extend);
}

CodePosition CodeView::Snap(CodePosition position) noexcept {
    if (position.column == 0 || position.column >= document_.Line(position.line).ByteCount()) {
        return position;
    }

    const CodeLineLabel* item = LineLabel(position.line);
    return {position.line, item ? item->SnapColumn(position.column) : position.column};
}

CodePosition CodeView::Adjacent(CodePosition position, bool forward) noexcept {
    const usize bytes = document_.Line(position.line).ByteCount();
    if (forward && position.column >= bytes) {
        return position.line + 1 < document_.LineCount() ? CodePosition{position.line + 1, 0}
                                                         : position;
    }

    if (!forward && position.column == 0) {
        return position.line == 0
                   ? position
                   : CodePosition{position.line - 1, document_.Line(position.line - 1).ByteCount()};
    }

    const CodeLineLabel* item = LineLabel(position.line);
    if (!item) {
        return position;
    }

    return {position.line,
            forward ? item->NextColumn(position.column) : item->PreviousColumn(position.column)};
}

CodePosition CodeView::WordStop(CodePosition position, bool forward) noexcept {
    const StringView text = document_.Line(position.line);
    const usize bytes = text.ByteCount();
    const CodeLineLabel* item = LineLabel(position.line);
    Array<usize> breaks(allocator_);
    // 줄이 바뀌는 걸음이거나 단어를 나눌 수 없으면 글자 하나다.
    if (position.column == (forward ? bytes : 0) || !item ||
        !shaper_->FindWordBoundaries(text, breaks) || breaks.IsEmpty()) {
        return Adjacent(position, forward);
    }

    // 단어의 처음이면서 caret을 놓을 수 있는 자리다.
    const auto stopsAt = [&](usize column) noexcept {
        usize begin = 0;
        usize end = 0;
        return FindWordAt(text, breaks.View(), column, begin, end) && begin == column &&
               item->SnapColumn(column) == column;
    };
    if (forward) {
        for (const usize column : breaks) {
            if (column > position.column && column < bytes && stopsAt(column)) {
                return {position.line, column};
            }
        }

        return {position.line, bytes};
    }

    for (usize i = breaks.Size(); i > 0; --i) {
        const usize column = breaks[i - 1];
        if (column > 0 && column < position.column && stopsAt(column)) {
            return {position.line, column};
        }
    }

    return {position.line, 0};
}

CodePosition CodeView::HomeStop() const noexcept {
    const CodePosition caret = selection_.caret;
    const StringView text = document_.Line(caret.line);
    usize first = 0;
    while (first < text.ByteCount() && (text.Data()[first] == ' ' || text.Data()[first] == '\t')) {
        ++first;
    }

    return {caret.line, caret.column == first ? 0 : first};
}

bool CodeView::UnitAt(CodePosition position, DragUnit unit, CodeRange& range) const noexcept {
    const usize line = position.line;
    const StringView text = document_.Line(line);
    switch (unit) {
    case DragUnit::Character:
        range = {position, position};
        return true;
    case DragUnit::Word: {
        Array<usize> breaks(allocator_);
        usize begin = 0;
        usize end = 0;
        if (!shaper_->FindWordBoundaries(text, breaks) || breaks.IsEmpty() ||
            !FindWordAt(text, breaks.View(), position.column, begin, end)) {
            return false;
        }

        range = {{line, begin}, {line, end}};
        return true;
    }
    case DragUnit::Line:
        range = {{line, 0}, {line, text.ByteCount()}};
        return true;
    case DragUnit::FullLine:
        range = {{line, 0},
                 line + 1 < document_.LineCount() ? CodePosition{line + 1, 0} : document_.End()};
        return true;
    }

    return false;
}

} // namespace rocks::ui
