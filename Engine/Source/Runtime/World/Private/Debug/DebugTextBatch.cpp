#include <World/Debug/DebugTextBatch.h>

// view 하나의 디버그 글자다(Docs/Design/EngineRuntime 45.4절).
namespace rocks {

DebugTextBatch::DebugTextBatch(Allocator& allocator) noexcept
    : labels_(allocator), lines_(allocator), text_(allocator) {
}

void DebugTextBatch::AddLabel(const Vec3d& location, StringView text) noexcept {
    AddLabel(location, text, Color::White());
}

void DebugTextBatch::AddLabel(const Vec3d& location, StringView text, Color color) noexcept {
    if (text.IsEmpty() || !text.IsValidUtf8() || !location.IsFinite()) {
        return;
    }

    usize begin = 0;
    if (!Store(text, begin)) {
        return;
    }

    if (!labels_.TryPushBack(DebugTextLabel{location, color, begin, text.ByteCount()})) {
        incomplete_ = true;
    }
}

void DebugTextBatch::AddLine(StringView text) noexcept {
    AddLine(text, Color::White());
}

void DebugTextBatch::AddLine(StringView text, Color color) noexcept {
    if (!text.IsValidUtf8()) {
        return;
    }

    usize begin = 0;
    if (!Store(text, begin)) {
        return;
    }

    if (!lines_.TryPushBack(DebugTextLine{color, begin, text.ByteCount()})) {
        incomplete_ = true;
    }
}

StringView DebugTextBatch::TextOf(const DebugTextLabel& label) const noexcept {
    return StringView(text_.Data() + label.textBegin, label.textBytes);
}

StringView DebugTextBatch::TextOf(const DebugTextLine& line) const noexcept {
    return StringView(text_.Data() + line.textBegin, line.textBytes);
}

void DebugTextBatch::Clear() noexcept {
    labels_.Clear();
    lines_.Clear();
    text_.Clear();
    incomplete_ = false;
}

bool DebugTextBatch::Store(StringView text, usize& begin) noexcept {
    begin = text_.Size();
    if (IsFull() || !text_.TryAppend(Span<const char>(text.Data(), text.ByteCount()))) {
        incomplete_ = true;
        return false;
    }

    return true;
}

} // namespace rocks
