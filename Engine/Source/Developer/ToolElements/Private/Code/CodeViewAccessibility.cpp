#include "CodeLineLabels.h"

#include <ToolElements/Code/CodeView.h>

#include <Core/Hash/TypeHash.h>
#include <Core/Math/MathUtility.h>
#include <UiCore/TextInputPositions.h>
#include <UiFramework/Text/AccessibleTextWriter.h>
#include <UiFramework/Text/TextLabel.h>
#include <UiFramework/Text/TextShaper.h>

// 코드 편집기를 판독기에 내주는 부분이다(Docs/Design/UiToolkit 53.14.6절).

namespace rocks::ui {

namespace {

uint64 HashPosition(uint64 seed, CodePosition position) noexcept {
    return HashCombine(HashCombine(seed, position.line), position.column);
}

} // namespace

AccessibleRole CodeView::GetAccessibleRole() const noexcept {
    return AccessibleRole::TextEdit;
}

StringView CodeView::ShownLine(usize line) const noexcept {
    return composing_ && line == previewLine_ ? preview_.View() : document_.Line(line);
}

Result<bool> CodeView::GetAccessibleTextContent(AccessibleTextContent& content) const noexcept {
    if (!labels_ || lineHeight_ <= 0 || viewSize_.y <= 0) {
        return Result<bool>::Success(false);
    }

    const usize first = FirstVisibleLine();
    const usize last = VisibleLineEnd();
    for (usize line = first; line < last; ++line) {
        // 셰이핑하지 못한 줄이 있으면 위치가 어긋난다. 이유는 줄을 만들 때 로그에 남겼다.
        if (!labels_->Find(line)) {
            return Result<bool>::Success(false);
        }
    }

    if (first >= last) {
        return Result<bool>::Success(false);
    }

    const CodePosition anchor =
        composing_ ? CodePosition{previewLine_, previewAnchor_} : selection_.anchor;
    const CodePosition caret = CaretPosition();
    // 화면 위에 있으면 처음, 아래에 있으면 끝으로 맞춘다.
    usize anchorAt = 0;
    usize caretAt = 0;
    AccessibleTextWriter writer(allocator_, GetGeometry().render, content);
    const float left = TextLeft() - scrollLeft_;
    for (usize line = first; line < last; ++line) {
        const CodeLineLabel& item = *labels_->Find(line);
        const StringView text = ShownLine(line);
        const usize start = writer.ByteCount();
        const float top = LineTop(line);
        auto written = writer.BeginLine({top, top + lineHeight_});
        written = written ? item.WriteTo(allocator_, text, left, writer) : Move(written);
        const usize end = writer.ByteCount();
        const auto place = [&](CodePosition position, usize& at) noexcept {
            if (position.line == line) {
                at = math::Min(start + position.column, end);
            } else if (position.line > line) {
                at = end;
            }
        };
        place(anchor, anchorAt);
        place(caret, caretAt);
        if (written && line + 1 < last) {
            const float tail = left + item.Width();
            written = writer.AddCharacter("\n", {tail, tail});
        }

        if (!written) {
            return Result<bool>::Failure(written.Error());
        }
    }

    content.firstLine = static_cast<uint32>(first);
    content.selectionVersion = HashPosition(HashPosition(0, anchor), caret);
    auto finished = writer.Finish(*shaper_, anchorAt, caretAt);
    return finished ? Result<bool>::Success(true) : Result<bool>::Failure(finished.Error());
}

uint64 CodeView::AccessibleTextRevision() const noexcept {
    uint64 revision = MixHash(document_.Revision());
    if (composing_) {
        revision = HashCombine(revision, HashStringBytes(preview_.View()));
        revision = HashCombine(revision, previewAnchor_);
    }

    return HashPosition(HashPosition(revision, selection_.anchor), CaretPosition());
}

AccessibleActions CodeView::GetAccessibleActions() const noexcept {
    AccessibleActions actions(AccessibleAction::SelectText);
    actions.Add(AccessibleAction::RevealText);
    return actions;
}

CodePosition CodeView::FromAccessible(uint32 firstLine, uint32 offset) const noexcept {
    uint32 left = offset;
    for (usize line = firstLine; line < document_.LineCount(); ++line) {
        const StringView text = ShownLine(line);
        const uint32 length = text_input::Utf16Length(text);
        if (left <= length) {
            return {line, text_input::ToByteOffset(text, left)};
        }

        // 줄바꿈 글자 하나를 넘는다.
        left -= length + 1;
    }

    return document_.End();
}

void CodeView::RevealRange(const CodeRange& range) noexcept {
    // 끝을 먼저 맞추고 처음을 맞춰, 다 들어가지 않으면 처음이 남는다.
    const double top = static_cast<double>(range.begin.line) * lineHeight_;
    const double bottom = static_cast<double>(range.end.line + 1) * lineHeight_;
    SetScrollTop(math::Min(math::Max(scrollTop_, bottom - static_cast<double>(viewSize_.y)), top));
    if (const CodeLineLabel* item = LineLabel(range.begin.line)) {
        const float begin = item->XOf(range.begin.column);
        const float end = range.end.line == range.begin.line ? item->XOf(range.end.column) : begin;
        const float right = math::Max(begin, end) + CaretWidthFor(lineHeight_);
        SetScrollLeft(
            math::Min(math::Max(scrollLeft_, right - viewSize_.x), math::Min(begin, end)));
    }
}

bool CodeView::PerformAccessibleAction(AccessibleAction action,
                                       const AccessibleArgument& argument) noexcept {
    const bool selects = action == AccessibleAction::SelectText;
    // 조합은 caret 자리에 묶여 있다. 도중에 옮기지 않는다.
    if (!labels_ || lineHeight_ <= 0 || (selects && composing_) ||
        (!selects && action != AccessibleAction::RevealText)) {
        return false;
    }

    const AccessibleTextSpan& span = argument.span;
    const CodePosition begin = FromAccessible(span.firstLine, span.begin);
    const CodePosition end =
        span.end > span.begin ? FromAccessible(span.firstLine, span.end) : begin;
    if (selects) {
        document_.BreakMerge();
        goalX_.Reset();
        SetSelectionTo({begin, end}, true);
    } else {
        RevealRange({begin, end});
    }

    return true;
}

} // namespace rocks::ui
