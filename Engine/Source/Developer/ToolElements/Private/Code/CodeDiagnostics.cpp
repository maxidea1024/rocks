#include "CodeDiagnostics.h"

#include <ToolElements/Code/CodeDocument.h>

namespace rocks::ui {

CodeDiagnostics::CodeDiagnostics(Allocator& allocator, const CodeDocument& document) noexcept
    : allocator_(allocator), document_(document), items_(allocator) {
}

Result<void> CodeDiagnostics::Set(Span<const CodeDiagnostic> diagnostics) noexcept {
    Array<CodeDiagnostic> items(allocator_);
    if (auto reserved = items.TryReserve(diagnostics.Size()); !reserved) {
        return reserved;
    }

    for (const CodeDiagnostic& from : diagnostics) {
        const CodePosition begin = ClampPosition(from.range.begin);
        const CodePosition end = ClampPosition(from.range.end);
        CodeDiagnostic item{.range = {begin, end < begin ? begin : end},
                            .severity = from.severity,
                            .message = from.message.Clone()};
        // 같은 자리면 받은 순서를 지킨다. 컴파일러는 대개 줄 순서로 주므로 옮길 일이 적다.
        usize at = items.Size();
        (void)items.TryPushBack(Move(item));
        while (at > 0 && items[at].range.begin < items[at - 1].range.begin) {
            CodeDiagnostic held = Move(items[at]);
            items[at] = Move(items[at - 1]);
            items[at - 1] = Move(held);
            --at;
        }
    }

    items_ = Move(items);
    return Result<void>::Success();
}

void CodeDiagnostics::OnChanged(const CodeChange& change) noexcept {
    const usize removedEnd = change.firstLine + change.removedLines;
    usize kept = 0;
    for (usize i = 0; i < items_.Size(); ++i) {
        CodeRange& range = items_[i].range;
        if (range.end.line >= change.firstLine && range.begin.line < removedEnd) {
            continue;
        }

        if (range.begin.line >= removedEnd) {
            range.begin.line = range.begin.line - change.removedLines + change.insertedLines;
            range.end.line = range.end.line - change.removedLines + change.insertedLines;
        }

        if (kept != i) {
            items_[kept] = Move(items_[i]);
        }

        ++kept;
    }

    (void)items_.TryRemoveAt(kept, items_.Size() - kept);
}

void CodeDiagnostics::Hold(usize firstLine, usize lines) noexcept {
    heldFirst_ = firstLine;
    heldLines_ = lines;
}

void CodeDiagnostics::Release() noexcept {
    heldLines_ = 0;
}

usize CodeDiagnostics::ListedLine(usize shown) const noexcept {
    if (heldLines_ == 0 || shown < heldFirst_) {
        return shown;
    }

    return shown == heldFirst_ ? IndexNone : shown + heldLines_ - 1;
}

CodePosition CodeDiagnostics::ClampPosition(CodePosition at) const noexcept {
    if (heldLines_ == 0 || at.line < heldFirst_) {
        return document_.Clamp(at);
    }

    // 치운 줄의 글은 볼 수 없다. 열은 그릴 때 줄 길이에 맞춘다.
    const usize hidden = heldLines_ - 1;
    if (at.line <= heldFirst_ + hidden) {
        return at;
    }

    CodePosition clamped = document_.Clamp({at.line - hidden, at.column});
    clamped.line += hidden;
    return clamped;
}

Span<const CodeDiagnostic> CodeDiagnostics::Items() const noexcept {
    return items_.View();
}

} // namespace rocks::ui
