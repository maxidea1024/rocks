#include <Core/Diagnostics/Log.h>
#include <ToolElements/Code/CodeDocument.h>
#include <ToolElements/Code/CodeHighlighter.h>
#include <ToolElements/Code/CodeTokenizer.h>
#include <ToolElements/ToolElementsLog.h>

#include "ArraySplice.h"

namespace rocks::ui {

namespace {

// 빈 줄만 있는 문서도 한 번에 다 돌지 않게 줄마다 더 세는 byte다.
constexpr usize LineCost = 32;

// 조각이 줄을 빈틈없이 덮고 글자 가운데를 자르지 않는지다.
bool CoversLine(StringView line, const Array<CodeToken>& tokens) noexcept {
    usize begin = 0;
    for (const CodeToken& token : tokens) {
        const bool edge = token.end == line.ByteCount() ||
                          (token.end < line.ByteCount() &&
                           (static_cast<uint8>(line.Data()[token.end]) & 0xC0u) != 0x80u);
        if (token.end <= begin || !edge) {
            return false;
        }

        begin = token.end;
    }

    return begin == line.ByteCount();
}

} // namespace

CodeHighlighter::CodeHighlighter(Allocator& allocator, const CodeDocument& document) noexcept
    : allocator_(allocator), document_(document), lines_(allocator), scratch_(allocator) {
}

CodeHighlighter::~CodeHighlighter() noexcept = default;

Result<void> CodeHighlighter::SetTokenizer(SharedPtr<const CodeTokenizer> tokenizer) noexcept {
    if (tokenizer) {
        if (auto reset = ResetStates(); !reset) {
            return reset;
        }
    } else {
        lines_.Clear();
        resetNeeded_ = false;
    }

    tokenizer_ = Move(tokenizer);
    warned_ = false;
    return Result<void>::Success();
}

const CodeTokenizer* CodeHighlighter::Tokenizer() const noexcept {
    return tokenizer_.Get();
}

Result<void> CodeHighlighter::ResetStates() noexcept {
    Array<LineState> lines(allocator_);
    if (auto sized = lines.TryResize(document_.LineCount()); !sized) {
        return sized;
    }

    lines_ = Move(lines);
    firstDirty_ = 0;
    resetNeeded_ = false;
    return Result<void>::Success();
}

void CodeHighlighter::OnChanged(const CodeChange& change) noexcept {
    if (!tokenizer_ || resetNeeded_) {
        return;
    }

    if (change.firstLine + change.removedLines > lines_.Size()) {
        resetNeeded_ = true;
        return;
    }

    // 새 줄은 첫 줄의 시작 state를 이어받는다. 아래 줄은 그대로 두고, 새 줄의 끝 state가 다르면
    // Update가 이어서 고친다.
    const LineState guess{.state = StateAt(change.firstLine), .dirty = true};
    if (change.removedLines == change.insertedLines) {
        for (usize i = 0; i < change.insertedLines; ++i) {
            lines_[change.firstLine + i] = guess;
        }
    } else {
        moved_ += lines_.Size() - (change.firstLine + change.removedLines);
        if (moved_ > SpliceMoveLimit) {
            resetNeeded_ = true;
            return;
        }

        Array<LineState> inserted(allocator_);
        auto ready = inserted.TryReserve(change.insertedLines);
        if (ready) {
            ready = lines_.TryEnsureCapacity(lines_.Size() - change.removedLines +
                                             change.insertedLines);
        }

        if (!ready) {
            resetNeeded_ = true;
            return;
        }

        for (usize i = 0; i < change.insertedLines; ++i) {
            (void)inserted.TryPushBack(guess);
        }

        SpliceArray(lines_, change.firstLine, change.removedLines, inserted.View());
    }

    firstDirty_ = change.firstLine < firstDirty_ ? change.firstLine : firstDirty_;
}

bool CodeHighlighter::IsPending() const noexcept {
    return tokenizer_ && (resetNeeded_ || firstDirty_ < lines_.Size());
}

Result<void> CodeHighlighter::Update(usize byteBudget) noexcept {
    if (!tokenizer_) {
        return Result<void>::Success();
    }

    moved_ = 0;
    if (resetNeeded_) {
        if (auto reset = ResetStates(); !reset) {
            return reset;
        }
    }

    usize spent = 0;
    for (; firstDirty_ < lines_.Size(); ++firstDirty_) {
        LineState& line = lines_[firstDirty_];
        if (!line.dirty) {
            continue;
        }

        if (spent >= byteBudget) {
            break;
        }

        const StringView text = document_.Line(firstDirty_);
        auto next = Run(text, line.state, scratch_);
        if (!next) {
            return Result<void>::Failure(next.Error());
        }

        line.dirty = false;
        ++updatedLines_;
        spent += text.ByteCount() + LineCost;
        if (firstDirty_ + 1 < lines_.Size() && lines_[firstDirty_ + 1].state != next.Value()) {
            lines_[firstDirty_ + 1] = {.state = next.Value(), .dirty = true};
        }
    }

    return Result<void>::Success();
}

uint32 CodeHighlighter::StateAt(usize line) const noexcept {
    return line < lines_.Size() ? lines_[line].state : 0;
}

Result<void> CodeHighlighter::Tokenize(usize line, Array<CodeToken>& out) const noexcept {
    return TokenizeText(line, document_.Line(line), out);
}

Result<void> CodeHighlighter::TokenizeText(usize line, StringView text,
                                           Array<CodeToken>& out) const noexcept {
    auto done = Run(text, StateAt(line), out);
    return done ? Result<void>::Success() : Result<void>::Failure(done.Error());
}

Result<uint32> CodeHighlighter::Run(StringView text, uint32 state,
                                    Array<CodeToken>& out) const noexcept {
    out.Clear();
    uint32 next = 0;
    if (tokenizer_) {
        auto done = tokenizer_->TokenizeLine(text, state, out);
        if (!done) {
            out.Clear();
            return done;
        }

        next = done.Value();
        if (CoversLine(text, out)) {
            return done;
        }

        if (!warned_) {
            warned_ = true;
            Log::Warning(LogToolElements,
                         "The code tokenizer returned tokens that do not cover the line; the line "
                         "is drawn without highlighting");
        }

        out.Clear();
    }

    if (!text.IsEmpty()) {
        if (auto added = out.TryPushBack({text.ByteCount(), CodeTokenKind::Text}); !added) {
            return Result<uint32>::Failure(added.Error());
        }
    }

    return Result<uint32>::Success(next);
}

uint64 CodeHighlighter::UpdatedLineCount() const noexcept {
    return updatedLines_;
}

} // namespace rocks::ui
