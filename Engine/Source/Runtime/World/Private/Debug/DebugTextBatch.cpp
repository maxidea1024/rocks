#include <World/Debug/DebugTextBatch.h>

#include <Core/Math/MathUtility.h>
#include <Core/Move.h>

// view 하나의 디버그 글자다(Docs/Design/EngineRuntime 45.4절, Docs/Design/GameplayDebugger 2장).
namespace rocks {

namespace {

constexpr Color NoBackground(0, 0, 0, 0);

bool IsUsableOffset(float x) noexcept {
    return math::IsFinite(x) && x >= 0.0f;
}

float CutPixels(float pixels) noexcept {
    return math::Min(pixels, DebugTextMaxPixels);
}

} // namespace

DebugTextBatch::DebugTextBatch(Allocator& allocator) noexcept
    : labels_(allocator), lines_(allocator), runs_(allocator), bars_(allocator),
      columns_(allocator), text_(allocator) {
}

void DebugTextBatch::AddLabel(const Vec3d& location, StringView text) noexcept {
    AddLabel(location, text, Color::White());
}

void DebugTextBatch::AddLabel(const Vec3d& location, StringView text, Color color,
                              DebugTextAnchor anchor) noexcept {
    if (text.IsEmpty() || !text.IsValidUtf8() || !location.IsFinite()) {
        return;
    }

    usize begin = 0;
    if (IsFull() || !Store(text, begin) ||
        !labels_.TryPushBack(DebugTextLabel{location, color, begin, text.ByteCount(), anchor})) {
        incomplete_ = true;
        return;
    }

    ++itemCount_;
}

void DebugTextBatch::AddLine(StringView text) noexcept {
    AddLine(text, Color::White());
}

void DebugTextBatch::AddLine(StringView text, Color color) noexcept {
    if (!text.IsValidUtf8()) {
        return;
    }

    BeginLine();
    AddText(DebugTextRunFollows, text, color);
    lineOpen_ = false;
    lineDropped_ = false;
}

void DebugTextBatch::BeginLine() noexcept {
    (void)StartLine();
}

void DebugTextBatch::AddRun(StringView text) noexcept {
    AddRun(text, Color::White());
}

void DebugTextBatch::AddRun(StringView text, Color color) noexcept {
    if (!text.IsEmpty() && text.IsValidUtf8()) {
        AddText(DebugTextRunFollows, text, color);
    }
}

void DebugTextBatch::AddRunAt(float x, StringView text) noexcept {
    AddRunAt(x, text, Color::White());
}

void DebugTextBatch::AddRunAt(float x, StringView text, Color color) noexcept {
    if (IsUsableOffset(x) && !text.IsEmpty() && text.IsValidUtf8()) {
        AddText(CutPixels(x), text, color);
    }
}

void DebugTextBatch::SetLineBackground(Color color) noexcept {
    if (EnsureLine()) {
        background_ = color;
        for (usize index = lineStart_; index < lines_.Size(); ++index) {
            lines_[index].background = color;
        }
    }
}

void DebugTextBatch::AddLineBar(float x, float width, float fraction, Color color) noexcept {
    if (!IsUsableOffset(x) || !math::IsFinite(width) || width <= 0.0f ||
        !math::IsFinite(fraction) || !EnsureLine()) {
        return;
    }

    const DebugTextBar bar{CutPixels(x), CutPixels(width), math::Clamp(fraction, 0.0f, 1.0f),
                           color};
    if (IsFull() || !bars_.TryPushBack(bar)) {
        incomplete_ = true;
        return;
    }

    ++lines_[lines_.Size() - 1].barCount;
    ++itemCount_;
}

void DebugTextBatch::BeginColumns(float x) noexcept {
    ++columnGroups_;
    PushColumn(x);
}

void DebugTextBatch::BeginColumn(float x) noexcept {
    if (column_ == DebugTextNoColumn) {
        BeginColumns(x);
        return;
    }

    PushColumn(x);
}

void DebugTextBatch::EndColumns() noexcept {
    column_ = DebugTextNoColumn;
    lineOpen_ = false;
    lineDropped_ = false;
}

Span<const DebugTextRun> DebugTextBatch::RunsOf(const DebugTextLine& line) const noexcept {
    return Span<const DebugTextRun>(runs_.Data() + line.firstRun, line.runCount);
}

Span<const DebugTextBar> DebugTextBatch::BarsOf(const DebugTextLine& line) const noexcept {
    return Span<const DebugTextBar>(bars_.Data() + line.firstBar, line.barCount);
}

StringView DebugTextBatch::TextOf(const DebugTextLabel& label) const noexcept {
    return TextAt(label.textBegin, label.textBytes);
}

StringView DebugTextBatch::TextOf(const DebugTextRun& run) const noexcept {
    return TextAt(run.textBegin, run.textBytes);
}

void DebugTextBatch::Clear() noexcept {
    labels_.Clear();
    lines_.Clear();
    runs_.Clear();
    bars_.Clear();
    columns_.Clear();
    text_.Clear();
    itemCount_ = 0;
    column_ = DebugTextNoColumn;
    columnGroups_ = 0;
    lineStart_ = 0;
    background_ = NoBackground;
    lineOpen_ = false;
    lineDropped_ = false;
    incomplete_ = false;
}

bool DebugTextBatch::EnsureLine() noexcept {
    if (lineOpen_ || lineDropped_) {
        return lineOpen_;
    }

    return StartLine();
}

bool DebugTextBatch::StartLine() noexcept {
    background_ = NoBackground;
    lineStart_ = lines_.Size();
    return PushLine();
}

bool DebugTextBatch::PushLine() noexcept {
    DebugTextLine line;
    line.firstRun = runs_.Size();
    line.firstBar = bars_.Size();
    line.column = column_;
    line.background = background_;
    lineOpen_ = !IsFull() && lines_.TryPushBack(line).IsOk();
    lineDropped_ = !lineOpen_;
    if (!lineOpen_) {
        incomplete_ = true;
        return false;
    }

    ++itemCount_;
    return true;
}

void DebugTextBatch::PushRun(float x, StringView text, Color color) noexcept {
    DebugTextLine& line = lines_[lines_.Size() - 1];
    // 줄의 첫 조각은 줄과 함께 세었다.
    const bool counted = line.runCount == 0;
    usize begin = 0;
    if ((!counted && IsFull()) || !Store(text, begin) ||
        !runs_.TryPushBack(DebugTextRun{color, x, begin, text.ByteCount()})) {
        incomplete_ = true;
        return;
    }

    ++line.runCount;
    itemCount_ += counted ? 0 : 1;
}

void DebugTextBatch::AddText(float x, StringView text, Color color) noexcept {
    if (!EnsureLine()) {
        return;
    }

    usize begin = 0;
    for (usize index = 0; index <= text.ByteCount(); ++index) {
        const bool atEnd = index == text.ByteCount();
        if (!atEnd && text.Data()[index] != '\n') {
            continue;
        }

        // \r\n도 줄바꿈 하나다.
        const bool hasReturn = !atEnd && index > begin && text.Data()[index - 1] == '\r';
        const usize end = hasReturn ? index - 1 : index;
        if (end > begin) {
            PushRun(x, StringView(text.Data() + begin, end - begin), color);
        }

        if (atEnd || !PushLine()) {
            return;
        }

        begin = index + 1;
        x = DebugTextRunFollows;
    }
}

bool DebugTextBatch::Store(StringView text, usize& begin) noexcept {
    begin = text_.Size();
    return text_.TryAppend(Span<const char>(text.Data(), text.ByteCount())).IsOk();
}

void DebugTextBatch::PushColumn(float x) noexcept {
    lineOpen_ = false;
    lineDropped_ = false;
    if (!columns_.TryPushBack(
            DebugTextColumn{IsUsableOffset(x) ? CutPixels(x) : 0.0f, columnGroups_})) {
        // 단을 만들지 못하면 줄은 단 없이 쌓인다.
        column_ = DebugTextNoColumn;
        incomplete_ = true;
        return;
    }

    column_ = columns_.Size() - 1;
}

StringView DebugTextBatch::TextAt(usize begin, usize bytes) const noexcept {
    return bytes == 0 ? StringView() : StringView(text_.Data() + begin, bytes);
}

} // namespace rocks
