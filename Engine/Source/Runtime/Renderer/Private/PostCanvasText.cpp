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
    for (usize index = 0; index < count; ++index) {
        chars_[charCount_ + index] = static_cast<uint8>(data[index]);
    }

    charCount_ += count;
    ++lineCount_;
    return true;
}

} // namespace rocks::render
