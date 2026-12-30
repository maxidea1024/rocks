#include <Renderer/PostCanvasText.h>

#include <Core/Diagnostics/Log.h>
#include <Renderer/RendererLog.h>

namespace rocks::render {

bool PostCanvasText::AddShadowedString(int32 x, int32 y, StringView text,
                                       LinearColor color) noexcept {
    const usize count = text.ByteCount();
    if (count == 0) {
        return false;
    }

    if (lineCount_ >= PostCanvasMaxLines || count > PostCanvasMaxChars - charCount_) {
        if (!dropped_) {
            Log::Warning(LogRenderer,
                         "Renderer post canvas text is full ({Lines} lines, {Chars} characters); "
                         "the line at ({X}, {Y}) and later overflowing lines are not drawn",
                         lineCount_, charCount_, x, y);
        }

        dropped_ = true;
        return false;
    }

    PostCanvasLine& line = lines_[lineCount_];
    line.x = x;
    line.y = y;
    line.first = static_cast<uint32>(charCount_);
    line.count = static_cast<uint32>(count);
    line.color = color;
    const char* data = text.Data();
    bool replaced = false;
    for (usize index = 0; index < count; ++index) {
        const uint8 code = static_cast<uint8>(data[index]);
        const bool printable = code >= PostCanvasFirstPrintable && code <= PostCanvasLastPrintable;
        replaced = replaced || !printable;
        chars_[charCount_ + index] = printable ? code : PostCanvasReplacementChar;
    }

    if (replaced && !replaced_) {
        Log::Warning(LogRenderer,
                     "Renderer post canvas text line at ({X}, {Y}) has bytes outside printable "
                     "ASCII; the mini font draws them as '?' (reported once per list)",
                     x, y);
    }

    replaced_ = replaced_ || replaced;

    charCount_ += count;
    ++lineCount_;
    return true;
}

} // namespace rocks::render
