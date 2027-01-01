#include <ConsoleUi/ConsoleLogSink.h>

#include <Core/Diagnostics/Log.h>

namespace rocks::ui {

void ConsoleLogSink::WriteLines(StringView text, LogLevel level) noexcept {
    while (!text.IsEmpty()) {
        const usize end = text.Find("\n", StringComparison::CaseSensitive);
        const bool last = end == StringView::NotFound;
        StringView line = last ? text : text.SliceBytes(0, end);
        text = last ? StringView() : text.SliceBytes(end + 1, text.ByteCount() - end - 1);
        if (line.EndsWith("\r", StringComparison::CaseSensitive)) {
            line = line.SliceBytes(0, line.ByteCount() - 1);
        }

        if (line.IsEmpty()) {
            continue;
        }

        if (level == LogLevel::Warning) {
            Log::Warning(LogConsole, "{Line}", line);
        } else {
            Log::Info(LogConsole, "{Line}", line);
        }
    }
}

void ConsoleLogSink::Release(LogLevel level) noexcept {
    holding_ = false;
    WriteLines(held_.View(), level);
    held_.Clear();
}

Result<void> ConsoleLogSink::Write(StringView text) noexcept {
    if (!holding_) {
        WriteLines(text, LogLevel::Info);
        return Result<void>::Success();
    }

    // Write 하나가 끝나면 줄도 끝난다(콘솔 처리는 줄 단위로 쓴다).
    if (auto added = held_.TryAppend(text); !added) {
        return added;
    }

    return held_.TryAppend("\n");
}

} // namespace rocks::ui
