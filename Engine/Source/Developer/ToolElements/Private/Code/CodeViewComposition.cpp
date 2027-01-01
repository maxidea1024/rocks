#include "CodeDiagnostics.h"
#include "CodeLineLabels.h"
#include "CodeLineWidths.h"
#include "CodeText.h"

#include <ToolElements/Code/CodeView.h>

#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Core/Text/StringBuilder.h>
#include <UiCore/TextInputPositions.h>
#include <UiCore/TextInputService.h>
#include <UiFramework/Application/UiTimer.h>
#include <UiFramework/Text/TextLabel.h>
#include <UiFramework/Text/TextShaper.h>

// IME 문맥이다(Docs/Design/UiToolkit 53.13.4절). 문맥의 글은 caret 줄 하나이고, 조합 중에는 그 줄의
// 미리보기다. 문서는 조합이 끝날 때 한 번 바뀐다.
namespace rocks::ui {

namespace {

constexpr LogCategory LogCodeComposition{"ToolElements.Code"};

bool IsContinuationByte(char byte) noexcept {
    return (static_cast<uint8>(byte) & 0xC0) == 0x80;
}

// 두 글의 같은 앞부분 길이다(limit까지). 글자(코드 포인트) 경계로 맞춘다.
usize CommonPrefix(StringView a, StringView b, usize limit) noexcept {
    usize length = 0;
    limit = math::Min(limit, math::Min(a.ByteCount(), b.ByteCount()));
    while (length < limit && a.Data()[length] == b.Data()[length]) {
        ++length;
    }

    while (length > 0 && length < a.ByteCount() && IsContinuationByte(a.Data()[length])) {
        --length;
    }

    return length;
}

// 두 글의 같은 뒷부분 길이다(limit까지). 글자 경계로 맞춘다.
usize CommonSuffix(StringView a, StringView b, usize limit) noexcept {
    usize length = 0;
    limit = math::Min(limit, math::Min(a.ByteCount(), b.ByteCount()));
    while (length < limit &&
           a.Data()[a.ByteCount() - length - 1] == b.Data()[b.ByteCount() - length - 1]) {
        ++length;
    }

    while (length > 0 && IsContinuationByte(a.Data()[a.ByteCount() - length])) {
        --length;
    }

    return length;
}

// line 줄에서 시작하는 text 안의 byte 자리를 문서 자리로 바꾼다.
CodePosition PositionIn(StringView text, usize line, usize offset) noexcept {
    CodePosition at{line, offset};
    for (usize i = 0; i < offset; ++i) {
        if (text.Data()[i] == '\n') {
            ++at.line;
            at.column = offset - i - 1;
        }
    }

    return at;
}

} // namespace

void CodeView::ActivateTextInput() noexcept {
    textInput_ = FindTextInputService(focusUser_);
    if (textInput_) {
        textInput_->Activate(*this);
    }
}

Result<void> CodeView::HoldLines(const CodeRange& range) noexcept {
    if (diagnostics_) {
        diagnostics_->Hold(range.begin.line, range.end.line - range.begin.line + 1);
    }

    movingHeldLines_ = true;
    auto held = document_.HoldDelete(range);
    movingHeldLines_ = false;
    if (!held && diagnostics_) {
        diagnostics_->Release();
    }

    return held;
}

void CodeView::RestoreLines() noexcept {
    movingHeldLines_ = true;
    document_.RestoreHeld();
    movingHeldLines_ = false;
    if (diagnostics_) {
        diagnostics_->Release();
    }
}

void CodeView::AbandonComposition() noexcept {
    if (!composing_) {
        return;
    }

    composing_ = false;
    labels_->ClearPreview();
    preview_.Clear();
    RestoreLines();
    Refresh();
    if (textInput_) {
        textInput_->CancelComposition(*this);
    }
}

void CodeView::CommitCompositionForPointer() noexcept {
    // Deactivate가 OS 조합을 완료하고 확정을 적용한다(19.2절).
    if (const SharedPtr<TextInputService> service = textInput_) {
        service->Deactivate(*this);
        service->Activate(*this);
    }

    // 서비스가 확정하지 못했으면 미리보기를 그대로 확정한다.
    EndComposition();
}

StringView CodeView::ContextText(String& scratch) const noexcept {
    if (composing_) {
        return preview_.View();
    }

    const CodeRange range = selection_.Range();
    const StringView head = document_.Line(range.begin.line);
    if (range.begin.line == range.end.line) {
        return head;
    }

    const StringView kept = head.SliceBytes(0, range.begin.column);
    const StringView tail = document_.Line(range.end.line);
    const bool joined =
        scratch.TryAssign(kept) &&
        scratch.TryAppend(tail.SliceBytes(range.end.column, tail.ByteCount() - range.end.column));
    return joined ? scratch.View() : kept;
}

CodePosition CodeView::FromContext(usize offset, bool after) const noexcept {
    const CodeRange range = selection_.Range();
    if (range.begin.line == range.end.line) {
        return {range.begin.line, offset};
    }

    if (offset < range.begin.column || (offset == range.begin.column && !after)) {
        return {range.begin.line, offset};
    }

    return {range.end.line, range.end.column + offset - range.begin.column};
}

bool CodeView::IsReadOnly() const noexcept {
    return readOnly_;
}

bool CodeView::AllowsInputMethod() const noexcept {
    return !readOnly_ && labels_;
}

bool CodeView::IsComposing() const noexcept {
    return composing_;
}

uint32 CodeView::GetTextLength() const noexcept {
    String scratch(allocator_);
    return text_input::Utf16Length(ContextText(scratch));
}

void CodeView::GetSelection(uint32& begin, uint32& length) const noexcept {
    usize first = 0;
    usize last = 0;
    if (composing_) {
        first = math::Min(previewAnchor_, previewCaret_);
        last = math::Max(previewAnchor_, previewCaret_);
    } else {
        const CodeRange range = selection_.Range();
        first = range.begin.column;
        last = range.begin.line == range.end.line ? range.end.column : first;
    }

    String scratch(allocator_);
    const StringView text = ContextText(scratch);
    begin = text_input::ToUtf16Index(text, first);
    length = text_input::ToUtf16Index(text, last) - begin;
}

void CodeView::SetSelection(uint32 begin, uint32 length) noexcept {
    String scratch(allocator_);
    const StringView text = ContextText(scratch);
    const usize first = text_input::ToByteOffset(text, begin);
    const usize last = text_input::ToByteOffset(text, begin + length);
    if (composing_) {
        previewAnchor_ = first;
        previewCaret_ = last;
        followCaret_ = true;
        blink_.Restart(*this, focused_);
        Refresh();
        return;
    }

    // 지금 알린 선택을 되돌려 받은 것이면 여러 줄 선택을 줄이지 않는다.
    uint32 currentBegin = 0;
    uint32 currentLength = 0;
    GetSelection(currentBegin, currentLength);
    if (begin == currentBegin && length == currentLength) {
        return;
    }

    document_.BreakMerge();
    goalX_.Reset();
    SetSelectionTo({FromContext(first, false), FromContext(last, true)}, true);
}

Result<void> CodeView::GetText(uint32 begin, uint32 length, Array<char16_t>& out) const noexcept {
    String scratch(allocator_);
    const StringView text = ContextText(scratch);
    if (static_cast<uint64>(begin) + length > text_input::Utf16Length(text)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const usize first = text_input::ToByteOffset(text, begin);
    const usize last = text_input::ToByteOffset(text, begin + length);
    return text_input::AppendUtf16(text.SliceBytes(first, last - first), out);
}

void CodeView::SetText(uint32 begin, uint32 length, Span<const char16_t> text) noexcept {
    if (readOnly_ || !labels_) {
        return;
    }

    StringBuilder<> utf8(allocator_);
    String insertion(allocator_);
    if (!text_input::AppendUtf8(text, utf8) || !AppendWithLf(utf8.View(), insertion)) {
        return;
    }

    String scratch(allocator_);
    const StringView current = ContextText(scratch);
    const usize first = text_input::ToByteOffset(current, begin);
    const usize last = text_input::ToByteOffset(current, begin + length);
    if (!composing_) {
        // 조합 밖의 바꾸기는 편집 하나다.
        ReplaceRange({FromContext(first, false), FromContext(last, true)}, insertion.View(),
                     CodeEditKind::Separate);
        return;
    }

    String next(allocator_);
    if (!next.TryAppend(current.SliceBytes(0, first)) || !next.TryAppend(insertion.View()) ||
        !next.TryAppend(current.SliceBytes(last, current.ByteCount() - last))) {
        return;
    }

    preview_.Swap(next);
    previewAnchor_ = math::Min(previewAnchor_, preview_.ByteCount());
    previewCaret_ = math::Min(previewCaret_, preview_.ByteCount());
    labels_->SetPreview(previewLine_, preview_);
    followCaret_ = true;
    Refresh();
}

Optional<uint32> CodeView::GetCharacterIndexFromPoint(Vec2 window) const noexcept {
    AffineTransform2D inverse;
    const CodeRange range = selection_.Range();
    const usize line = composing_ ? previewLine_ : range.begin.line;
    const CodeLineLabel* item = labels_ ? labels_->Find(line) : nullptr;
    if (!item || !item->label->GetGeometry().render.TryInverse(inverse)) {
        return {};
    }

    String scratch(allocator_);
    usize column = item->ColumnAt(inverse.Apply(window).x);
    if (!composing_ && range.begin.line != range.end.line) {
        column = math::Min(column, range.begin.column);
    }

    return text_input::ToUtf16Index(ContextText(scratch), column);
}

Box2<float> CodeView::ToWindow(const Box2<float>& local) const noexcept {
    const auto& render = GetGeometry().render;
    const Vec2 a = render.Apply(local.min);
    const Vec2 b = render.Apply(local.max);
    return {{math::Min(a.x, b.x), math::Min(a.y, b.y)}, {math::Max(a.x, b.x), math::Max(a.y, b.y)}};
}

bool CodeView::GetTextBounds(uint32 begin, uint32 length, Box2<float>& window) const noexcept {
    if (!labels_) {
        return false;
    }

    String scratch(allocator_);
    const StringView text = ContextText(scratch);
    const usize first = text_input::ToByteOffset(text, begin);
    const usize last = text_input::ToByteOffset(text, begin + length);
    const CodePosition from =
        composing_ ? CodePosition{previewLine_, first} : FromContext(first, false);
    const CodePosition to = composing_ ? CodePosition{previewLine_, last} : FromContext(last, true);
    const CodeLineLabel* item = labels_->Find(from.line);
    if (!item) {
        return false;
    }

    const float left = item->XOf(from.column);
    // 지운 것으로 보이는 선택을 걸치면 앞부분만 답한다.
    const float right = to.line == from.line ? item->XOf(to.column) : left;
    const float origin = TextLeft() - scrollLeft_;
    const float top = LineTop(from.line);
    window = ToWindow({{origin + math::Min(left, right), top},
                       {origin + math::Max(left, right), top + lineHeight_}});
    return true;
}

bool CodeView::GetScreenBounds(Box2<float>& window) const noexcept {
    window = ToWindow({{0, 0}, GetGeometry().size});
    return true;
}

void CodeView::BeginComposition() noexcept {
    if (composing_ || readOnly_ || !labels_) {
        return;
    }

    const CodeRange range = selection_.Range();
    String scratch(allocator_);
    // 이은 줄을 만들지 못하면(메모리 부족) 앞부분만 온다. 그 글로 조합하면 뒷부분이 사라지므로
    // 길이를 확인한다.
    const bool several = range.begin.line != range.end.line;
    const usize expected =
        several ? range.begin.column + document_.Line(range.end.line).ByteCount() - range.end.column
                : document_.Line(range.begin.line).ByteCount();
    auto begun = preview_.TryAssign(ContextText(scratch));
    if (begun && preview_.ByteCount() != expected) {
        begun = Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    if (begun && several) {
        begun = HoldLines(range);
    }

    if (!begun) {
        preview_.Clear();
        Log::Error(LogCodeComposition, "The text composition could not be started: {Error}",
                   ErrorCodeName(begun.Error()));
        return;
    }

    composing_ = true;
    previewLine_ = range.begin.line;
    previewAnchor_ = several ? range.begin.column : selection_.anchor.column;
    previewCaret_ = several ? range.begin.column : selection_.caret.column;
    compositionBegin_ = compositionEnd_ = range.begin.column;
    labels_->SetPreview(previewLine_, preview_);
    Refresh();
}

void CodeView::UpdateCompositionRange(uint32 begin, uint32 length) noexcept {
    String scratch(allocator_);
    const StringView text = ContextText(scratch);
    compositionBegin_ = text_input::ToByteOffset(text, begin);
    compositionEnd_ = text_input::ToByteOffset(text, begin + length);
    InvalidatePaint();
}

void CodeView::EndComposition() noexcept {
    if (!composing_) {
        return;
    }

    composing_ = false;
    labels_->ClearPreview();
    RestoreLines();
    goalX_.Reset();

    // 미리보기에서 원래 글과 같은 앞뒤를 빼고 바뀐 곳만 한 번에 바꾼다.
    const CodeRange range = selection_.Range();
    const StringView shown = preview_.View();
    const StringView tail = document_.Line(range.end.line);
    const usize prefix = CommonPrefix(shown, document_.Line(range.begin.line), range.begin.column);
    const usize suffix = CommonSuffix(
        shown, tail, math::Min(tail.ByteCount() - range.end.column, shown.ByteCount() - prefix));
    const CodeRange replaced{{range.begin.line, prefix},
                             {range.end.line, tail.ByteCount() - suffix}};
    const StringView inserted = shown.SliceBytes(prefix, shown.ByteCount() - suffix - prefix);
    const bool several = range.begin.line != range.end.line;
    const bool cancelled =
        inserted.IsEmpty() && (replaced.IsEmpty() || (several && replaced == range));
    const CodeSelection after{PositionIn(shown, range.begin.line, previewAnchor_),
                              PositionIn(shown, range.begin.line, previewCaret_)};
    if (cancelled) {
        // 여러 줄 선택은 그대로 돌아온다.
        preview_.Clear();
        SetSelectionTo(several ? selection_ : after, true);
        return;
    }

    const auto done =
        document_.Replace(replaced, inserted, selection_,
                          replaced.IsEmpty() ? CodeEditKind::Typing : CodeEditKind::Separate);
    preview_.Clear();
    if (!done) {
        Log::Error(LogCodeComposition, "The composed text could not be inserted: {Error}",
                   ErrorCodeName(done.Error()));
        SetSelectionTo(selection_, true);
        return;
    }

    SetSelectionTo(after, true);
    document_.SetLastSelection(selection_);
    NotifyChanged();
}

} // namespace rocks::ui
