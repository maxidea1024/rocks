#include <ToolElements/Code/CodeDocument.h>

#include "ArraySplice.h"
#include "CodeText.h"

namespace rocks::ui {

namespace {

// column이 줄 안이고 글자(코드 포인트)의 처음이나 줄 끝인지다.
bool IsCharacterEdge(StringView line, usize column) noexcept {
    return column == line.ByteCount() ||
           (column < line.ByteCount() &&
            (static_cast<uint8>(line.Data()[column]) & 0xC0u) != 0x80u);
}

bool IsSpace(char value) noexcept {
    return value == ' ' || value == '\t';
}

// begin에 text(\n 줄 끝)를 넣었을 때의 끝 자리다.
CodePosition EndOf(CodePosition begin, StringView text) noexcept {
    CodePosition end = begin;
    end.column += text.ByteCount();
    for (usize i = 0; i < text.ByteCount(); ++i) {
        if (text.Data()[i] == '\n') {
            ++end.line;
            end.column = text.ByteCount() - i - 1;
        }
    }

    return end;
}

StringView From(StringView line, usize column) noexcept {
    return line.SliceBytes(column, line.ByteCount() - column);
}

} // namespace

CodeDocument::Step::Step(Allocator& allocator) noexcept
    : patches(allocator), removed(allocator), inserted(allocator) {
}

usize CodeDocument::Step::ByteCount() const noexcept {
    return removed.ByteCount() + inserted.ByteCount() + patches.Size() * sizeof(Patch);
}

CodeDocument::Prepared::Prepared(Allocator& allocator) noexcept
    : lines(allocator), blocks(allocator), rebuilt(allocator) {
}

CodeDocument::CodeDocument(Allocator& allocator) noexcept
    : allocator_(allocator), lines_(allocator), undo_(allocator), redo_(allocator) {
}

CodeDocument::~CodeDocument() noexcept = default;

Result<void> CodeDocument::SetText(StringView text) noexcept {
    if (!text.IsValidUtf8()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    Array<String> lines(allocator_);
    LineEnding ending = LineEnding::Lf;
    if (auto split = AppendLines(allocator_, text, lines, &ending); !split) {
        return split;
    }

    const usize before = LineCount();
    lines_ = Move(lines);
    ending_ = ending;
    held_.Reset();
    undo_.Clear();
    redo_.Clear();
    historyBytes_ = 0;
    savedDepth_ = usize{0};
    mergeBroken_ = true;
    ++revision_;
    changed_.ExecuteIfBound(CodeChange{0, before, lines_.Size()});
    return Result<void>::Success();
}

Result<void> CodeDocument::CopyText(String& out) const noexcept {
    const StringView ending = LineEndingText(ending_);
    usize bytes = out.ByteCount();
    for (const String& line : lines_) {
        bytes += line.ByteCount() + ending.ByteCount();
    }

    if (auto reserved = out.TryReserve(bytes); !reserved) {
        return reserved;
    }

    for (usize i = 0; i < LineCount(); ++i) {
        if (i != 0) {
            (void)out.TryAppend(ending);
        }

        (void)out.TryAppend(Line(i));
    }

    return Result<void>::Success();
}

Result<void> CodeDocument::CopyRange(const CodeRange& range, String& out) const noexcept {
    if (!IsValid(range)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    for (usize i = range.begin.line; i <= range.end.line; ++i) {
        const StringView line = Line(i);
        const usize begin = i == range.begin.line ? range.begin.column : 0;
        const usize end = i == range.end.line ? range.end.column : line.ByteCount();
        if (auto added = out.TryAppend(line.SliceBytes(begin, end - begin)); !added) {
            return added;
        }

        if (i != range.end.line) {
            if (auto added = out.TryAppend("\n"); !added) {
                return added;
            }
        }
    }

    return Result<void>::Success();
}

usize CodeDocument::LineCount() const noexcept {
    // 첫 SetText 전에도 빈 줄 하나로 보인다.
    return lines_.IsEmpty() ? 1 : lines_.Size();
}

StringView CodeDocument::Line(usize line) const noexcept {
    return line < lines_.Size() ? lines_[line].View() : StringView{};
}

CodePosition CodeDocument::End() const noexcept {
    const usize last = LineCount() - 1;
    return {last, Line(last).ByteCount()};
}

CodePosition CodeDocument::Clamp(CodePosition position) const noexcept {
    if (position.line >= LineCount()) {
        return End();
    }

    const StringView line = Line(position.line);
    return {position.line, line.LeftBytesAtCodePoint(position.column).ByteCount()};
}

LineEnding CodeDocument::GetLineEnding() const noexcept {
    return ending_;
}

void CodeDocument::SetLineEnding(LineEnding ending) noexcept {
    if (ending_ != ending) {
        ending_ = ending;
        savedDepth_.Reset();
        ++revision_;
    }
}

bool CodeDocument::IsValid(const CodeRange& range) const noexcept {
    return range.begin <= range.end && range.end.line < LineCount() &&
           IsCharacterEdge(Line(range.begin.line), range.begin.column) &&
           IsCharacterEdge(Line(range.end.line), range.end.column);
}

Result<void> CodeDocument::Describe(Span<const CodeReplacement> replacements,
                                    Step& step) const noexcept {
    if (auto reserved = step.patches.TryReserve(replacements.Size()); !reserved) {
        return reserved;
    }

    CodePosition oldEnd{};
    CodePosition newEnd{};
    for (const CodeReplacement& replacement : replacements) {
        const CodeRange& range = replacement.range;
        if (!IsValid(range) || range.begin < oldEnd || !replacement.text.IsValidUtf8()) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        const usize removedFrom = step.removed.ByteCount();
        const usize insertedFrom = step.inserted.ByteCount();
        if (auto copied = CopyRange(range, step.removed); !copied) {
            return copied;
        }

        if (auto added = AppendWithLf(replacement.text, step.inserted); !added) {
            return added;
        }

        // 앞 구간들이 바뀐 만큼 옮긴 자리다.
        CodePosition begin = range.begin;
        if (begin.line == oldEnd.line) {
            begin.column = newEnd.column + (begin.column - oldEnd.column);
        }

        begin.line = newEnd.line + (begin.line - oldEnd.line);
        oldEnd = range.end;
        newEnd = EndOf(begin, From(step.inserted.View(), insertedFrom));
        (void)step.patches.TryPushBack({.before = range,
                                        .after = {begin, newEnd},
                                        .removedBytes = step.removed.ByteCount() - removedFrom,
                                        .insertedBytes = step.inserted.ByteCount() - insertedFrom});
    }

    return Result<void>::Success();
}

Result<void> CodeDocument::Prepare(const Step& step, bool forward, Prepared& prepared) noexcept {
    if (lines_.IsEmpty()) {
        if (auto first = lines_.TryPushBack(String(allocator_)); !first) {
            return first;
        }
    }

    const StringView text = forward ? step.inserted.View() : step.removed.View();
    String joined(allocator_);
    usize textAt = 0;
    usize added = 0;
    usize removed = 0;
    bool sameCounts = true;
    usize i = 0;
    while (i < step.patches.Size()) {
        const auto rangeOf = [&step, forward](usize index) noexcept -> const CodeRange& {
            const Patch& patch = step.patches[index];
            return forward ? patch.before : patch.after;
        };
        const usize firstLine = rangeOf(i).begin.line;
        joined.Clear();
        auto done = joined.TryAppend(Line(firstLine).SliceBytes(0, rangeOf(i).begin.column));
        CodePosition end{};
        // 앞 구간이 끝난 줄에서 시작하는 구간은 같은 묶음이다.
        for (bool more = true; done && more;) {
            const Patch& patch = step.patches[i];
            const usize bytes = forward ? patch.insertedBytes : patch.removedBytes;
            done = joined.TryAppend(text.SliceBytes(textAt, bytes));
            textAt += bytes;
            end = rangeOf(i).end;
            ++i;
            more = i < step.patches.Size() && rangeOf(i).begin.line == end.line;
            if (done && more) {
                done = joined.TryAppend(
                    Line(end.line).SliceBytes(end.column, rangeOf(i).begin.column - end.column));
            }
        }

        if (done) {
            done = joined.TryAppend(From(Line(end.line), end.column));
        }

        const usize firstNewLine = prepared.lines.Size();
        if (done) {
            done = AppendLines(allocator_, joined.View(), prepared.lines, nullptr);
        }

        if (!done) {
            return done;
        }

        const Block block{.firstLine = firstLine,
                          .removedLines = end.line - firstLine + 1,
                          .firstNewLine = firstNewLine,
                          .insertedLines = prepared.lines.Size() - firstNewLine};
        if (auto pushed = prepared.blocks.TryPushBack(block); !pushed) {
            return pushed;
        }

        added += block.insertedLines;
        removed += block.removedLines;
        sameCounts = sameCounts && block.insertedLines == block.removedLines;
    }

    const usize lineCount = lines_.Size() - removed + added;
    prepared.rebuild = !sameCounts && prepared.blocks.Size() > 1;
    return prepared.rebuild ? prepared.rebuilt.TryReserve(lineCount)
                            : lines_.TryEnsureCapacity(lineCount);
}

void CodeDocument::Commit(Prepared& prepared) noexcept {
    ++revision_;
    if (!prepared.rebuild) {
        for (const Block& block : prepared.blocks) {
            SpliceArray(
                lines_, block.firstLine, block.removedLines,
                Span<String>(prepared.lines.Data() + block.firstNewLine, block.insertedLines));
        }

        return;
    }

    usize next = 0;
    const auto keepUntil = [this, &next, &prepared](usize line) noexcept {
        for (; next < line; ++next) {
            (void)prepared.rebuilt.TryPushBack(Move(lines_[next]));
        }
    };
    for (const Block& block : prepared.blocks) {
        keepUntil(block.firstLine);
        for (usize i = 0; i < block.insertedLines; ++i) {
            (void)prepared.rebuilt.TryPushBack(Move(prepared.lines[block.firstNewLine + i]));
        }

        next += block.removedLines;
    }

    keepUntil(lines_.Size());
    lines_ = Move(prepared.rebuilt);
}

void CodeDocument::NotifyBlocks(Span<const Block> blocks) noexcept {
    usize added = 0;
    usize removed = 0;
    for (const Block& block : blocks) {
        changed_.ExecuteIfBound(
            CodeChange{block.firstLine + added - removed, block.removedLines, block.insertedLines});
        added += block.insertedLines;
        removed += block.removedLines;
    }
}

Result<CodePosition> CodeDocument::Replace(const CodeRange& range, StringView text,
                                           const CodeSelection& before,
                                           CodeEditKind kind) noexcept {
    if (held_) {
        return Result<CodePosition>::Failure(ErrorCode::NotReady);
    }

    Step step(allocator_);
    const CodeReplacement replacement{range, text};
    auto done = Describe({&replacement, 1}, step);
    Prepared prepared(allocator_);
    if (done) {
        done = Prepare(step, true, prepared);
    }

    if (!done) {
        return Result<CodePosition>::Failure(done.Error());
    }

    const CodePosition end = step.patches[0].after.end;
    step.kind = kind;
    step.selectionBefore = before;
    step.selectionAfter = CodeSelection::At(end);
    const bool merge = CanMerge(step);
    done = merge ? MergeIntoLast(step) : undo_.TryEnsureCapacity(undo_.Size() + 1);
    if (!done) {
        return Result<CodePosition>::Failure(done.Error());
    }

    Commit(prepared);
    if (!merge) {
        Push(Move(step));
    }

    mergeBroken_ = false;
    NotifyBlocks(prepared.blocks.View());
    return Result<CodePosition>::Success(end);
}

Result<void> CodeDocument::ReplaceMany(Span<const CodeReplacement> replacements,
                                       const CodeSelection& before,
                                       const CodeSelection& after) noexcept {
    if (held_) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    if (replacements.IsEmpty()) {
        return Result<void>::Success();
    }

    Step step(allocator_);
    if (auto described = Describe(replacements, step); !described) {
        return described;
    }

    Prepared prepared(allocator_);
    if (auto done = Prepare(step, true, prepared); !done) {
        return done;
    }

    if (auto reserved = undo_.TryEnsureCapacity(undo_.Size() + 1); !reserved) {
        return reserved;
    }

    step.selectionBefore = before;
    step.selectionAfter = after;
    Commit(prepared);
    Push(Move(step));
    mergeBroken_ = true;
    NotifyBlocks(prepared.blocks.View());
    return Result<void>::Success();
}

void CodeDocument::SetLastSelection(const CodeSelection& after) noexcept {
    if (!undo_.IsEmpty()) {
        undo_.Last().selectionAfter = after;
    }
}

bool CodeDocument::CanMerge(const Step& next) const noexcept {
    if (mergeBroken_ || undo_.IsEmpty() || (savedDepth_ && *savedDepth_ == undo_.Size())) {
        return false;
    }

    const Step& last = undo_.Last();
    if (last.kind != next.kind || last.patches.Size() != 1) {
        return false;
    }

    const Patch& patch = next.patches[0];
    const CodeRange& done = last.patches[0].after;
    const StringView typed = next.inserted.View();
    if (next.kind == CodeEditKind::Typing) {
        const StringView before = last.inserted.View();
        // 줄이 바뀌거나 공백 뒤에 새 단어가 시작되면 나눈다.
        return patch.before.IsEmpty() && patch.before.begin == done.end && !typed.IsEmpty() &&
               !before.IsEmpty() && patch.after.begin.line == patch.after.end.line &&
               done.begin.line == done.end.line &&
               (!IsSpace(before.Data()[before.ByteCount() - 1]) || IsSpace(typed.Data()[0]));
    }

    return next.kind == CodeEditKind::Erasing && typed.IsEmpty() && last.inserted.IsEmpty() &&
           (patch.before.end == done.begin || patch.before.begin == done.begin);
}

Result<void> CodeDocument::MergeIntoLast(const Step& next) noexcept {
    Step& last = undo_.Last();
    Patch& patch = last.patches[0];
    const Patch& added = next.patches[0];
    if (next.kind == CodeEditKind::Typing) {
        if (auto appended = last.inserted.TryAppend(next.inserted.View()); !appended) {
            return appended;
        }

        patch.after.end = added.after.end;
        patch.insertedBytes = last.inserted.ByteCount();
        historyBytes_ += next.inserted.ByteCount();
    } else if (added.before.end == patch.after.begin) {
        // Backspace: 앞 글자가 앞에 붙는다.
        String removed(allocator_);
        auto joined = removed.TryAppend(next.removed.View());
        if (joined) {
            joined = removed.TryAppend(last.removed.View());
        }

        if (!joined) {
            return joined;
        }

        last.removed = Move(removed);
        patch.before.begin = added.before.begin;
        patch.after = added.after;
    } else {
        // Delete: 뒤 글자가 뒤에 붙는다. 지우기 전 문서에서의 끝도 그만큼 민다.
        if (auto appended = last.removed.TryAppend(next.removed.View()); !appended) {
            return appended;
        }

        patch.before.end = EndOf(patch.before.end, next.removed.View());
    }

    if (next.kind == CodeEditKind::Erasing) {
        patch.removedBytes = last.removed.ByteCount();
        historyBytes_ += next.removed.ByteCount();
    }

    last.selectionAfter = next.selectionAfter;
    return Result<void>::Success();
}

void CodeDocument::DropRedo() noexcept {
    for (const Step& step : redo_) {
        historyBytes_ -= step.ByteCount();
    }

    redo_.Clear();
    if (savedDepth_ && *savedDepth_ > undo_.Size()) {
        savedDepth_.Reset();
    }
}

void CodeDocument::Push(Step&& step) noexcept {
    DropRedo();
    historyBytes_ += step.ByteCount();
    (void)undo_.TryPushBack(Move(step));
    TrimHistory();
}

void CodeDocument::TrimHistory() noexcept {
    usize drop = 0;
    while (historyBytes_ > CodeHistoryByteLimit && drop + 1 < undo_.Size()) {
        historyBytes_ -= undo_[drop].ByteCount();
        ++drop;
    }

    if (drop == 0) {
        return;
    }

    (void)undo_.TryRemoveAt(0, drop);
    if (savedDepth_) {
        savedDepth_ = *savedDepth_ >= drop ? Optional<usize>(*savedDepth_ - drop) : NullOpt;
    }
}

bool CodeDocument::CanUndo() const noexcept {
    return !undo_.IsEmpty() && !held_;
}

bool CodeDocument::CanRedo() const noexcept {
    return !redo_.IsEmpty() && !held_;
}

Result<CodeSelection> CodeDocument::Undo() noexcept {
    if (!CanUndo()) {
        return Result<CodeSelection>::Failure(ErrorCode::NotFound);
    }

    Prepared prepared(allocator_);
    auto done = Prepare(undo_.Last(), false, prepared);
    if (done) {
        done = redo_.TryEnsureCapacity(redo_.Size() + 1);
    }

    if (!done) {
        return Result<CodeSelection>::Failure(done.Error());
    }

    const CodeSelection selection = undo_.Last().selectionBefore;
    Commit(prepared);
    (void)redo_.TryPushBack(Move(undo_.Last()));
    (void)undo_.TryRemoveAt(undo_.Size() - 1);
    mergeBroken_ = true;
    NotifyBlocks(prepared.blocks.View());
    return Result<CodeSelection>::Success(selection);
}

Result<CodeSelection> CodeDocument::Redo() noexcept {
    if (!CanRedo()) {
        return Result<CodeSelection>::Failure(ErrorCode::NotFound);
    }

    Prepared prepared(allocator_);
    auto done = Prepare(redo_.Last(), true, prepared);
    if (done) {
        done = undo_.TryEnsureCapacity(undo_.Size() + 1);
    }

    if (!done) {
        return Result<CodeSelection>::Failure(done.Error());
    }

    const CodeSelection selection = redo_.Last().selectionAfter;
    Commit(prepared);
    (void)undo_.TryPushBack(Move(redo_.Last()));
    (void)redo_.TryRemoveAt(redo_.Size() - 1);
    mergeBroken_ = true;
    NotifyBlocks(prepared.blocks.View());
    return Result<CodeSelection>::Success(selection);
}

void CodeDocument::BreakMerge() noexcept {
    mergeBroken_ = true;
}

void CodeDocument::ClearHistory() noexcept {
    const bool modified = IsModified();
    undo_.Clear();
    redo_.Clear();
    historyBytes_ = 0;
    mergeBroken_ = true;
    savedDepth_ = modified ? NullOpt : Optional<usize>(usize{0});
}

void CodeDocument::MarkSaved() noexcept {
    savedDepth_ = undo_.Size();
}

bool CodeDocument::IsModified() const noexcept {
    return held_ || !savedDepth_ || *savedDepth_ != undo_.Size();
}

Result<void> CodeDocument::HoldDelete(const CodeRange& range) noexcept {
    if (held_) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    if (!IsValid(range)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    String joined(allocator_);
    Held held{range.begin.line, Array<String>(allocator_)};
    const usize count = range.end.line - range.begin.line + 1;
    auto done = joined.TryAppend(Line(range.begin.line).SliceBytes(0, range.begin.column));
    if (done) {
        done = joined.TryAppend(From(Line(range.end.line), range.end.column));
    }

    if (done && lines_.IsEmpty()) {
        done = lines_.TryPushBack(String(allocator_));
    }

    if (done) {
        done = held.lines.TryReserve(count);
    }

    if (!done) {
        return done;
    }

    for (usize i = 0; i < count; ++i) {
        (void)held.lines.TryPushBack(Move(lines_[range.begin.line + i]));
    }

    SpliceArray(lines_, range.begin.line, count, Span<String>(&joined, 1));
    held_ = Move(held);
    ++revision_;
    changed_.ExecuteIfBound(CodeChange{range.begin.line, count, 1});
    return Result<void>::Success();
}

void CodeDocument::RestoreHeld() noexcept {
    if (!held_) {
        return;
    }

    // 치울 때 줄 배열의 용량을 줄이지 않았으므로 할당하지 않는다.
    Held held = Move(*held_);
    held_.Reset();
    SpliceArray(lines_, held.firstLine, 1, held.lines.View());
    ++revision_;
    changed_.ExecuteIfBound(CodeChange{held.firstLine, 1, held.lines.Size()});
}

bool CodeDocument::IsHolding() const noexcept {
    return held_.HasValue();
}

void CodeDocument::SetOnChanged(Delegate<void(const CodeChange&)>&& callback) noexcept {
    changed_ = Move(callback);
}

uint64 CodeDocument::Revision() const noexcept {
    return revision_;
}

} // namespace rocks::ui
