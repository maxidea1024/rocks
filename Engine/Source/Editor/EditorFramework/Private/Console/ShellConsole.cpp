#include "ShellConsole.h"

#include <EditorFramework/EditorFrameworkLog.h>

#include <Config/ConfigContext.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>

namespace rocks::editor {

namespace {

// 이름과 값을 나누는 글자다(콘솔 문법 — CVar 15절).
bool HasConsoleSeparator(StringView text) noexcept {
    return text.Contains(" ", StringComparison::CaseSensitive) ||
           text.Contains("\t", StringComparison::CaseSensitive);
}

Result<void> AppendCopy(StringView text, Array<String>& out) noexcept {
    String copy(out.GetAllocator());
    if (auto assigned = copy.TryAssign(text); !assigned) {
        return assigned;
    }

    return out.TryPushBack(Move(copy));
}

} // namespace

ShellConsole::ShellConsole(Allocator& allocator, config::ConfigContext* settings,
                           TryoutSettings tryout) noexcept
    : allocator_(allocator), settings_(settings), tryout_(Move(tryout)), history_(allocator) {
}

config::ConfigContext* ShellConsole::Context() noexcept {
    config::ConfigContext* tryout = tryout_.IsBound() ? tryout_.Execute() : nullptr;
    return tryout != nullptr ? tryout : settings_;
}

void ShellConsole::EnableHistoryFile(StringView directory) noexcept {
    if (auto loaded = history_.Load(directory); !loaded) {
        Log::Warning(LogEditorFramework,
                     "The console history could not be loaded ({Error}); it is kept for this run "
                     "only",
                     ErrorCodeName(loaded.Error()));
    }
}

void ShellConsole::Remember(StringView line) noexcept {
    Result<void> kept = history_.Add(line);
    if (kept && history_.CanSave()) {
        kept = history_.Save();
    }

    if (kept) {
        saveFailureReported_ = false;
        return;
    }

    // 줄마다 같은 경고를 되풀이하지 않는다(다시 저장되면 다음 실패를 또 알린다).
    if (!saveFailureReported_) {
        saveFailureReported_ = true;
        Log::Warning(LogEditorFramework, "The console history could not be saved ({Error})",
                     ErrorCodeName(kept.Error()));
    }
}

void ShellConsole::Execute(StringView line) noexcept {
    line = line.TrimAscii();
    config::ConfigContext* context = Context();
    if (line.IsEmpty() || context == nullptr) {
        return;
    }

    if (!sink_) {
        auto made = SharedPtr<ConsoleLogSink>::TryMake(allocator_, allocator_);
        if (!made) {
            Log::Error(LogConsole, "The console line could not run ({Error})",
                       ErrorCodeName(made.Error()));
            return;
        }

        sink_ = Move(made.Value());
    }

    Log::Info(LogConsole, "Cmd: {Line}", line);
    sink_->Hold();
    auto result = context->ExecuteConsoleLine(line, sink_);
    const bool rejected = !result || result.Value() == config::ConsoleLineResult::Rejected ||
                          result.Value() == config::ConsoleLineResult::Unknown;
    sink_->Release(rejected ? LogLevel::Warning : LogLevel::Info);
    if (!result) {
        Log::Error(LogConsole, "The console line could not run ({Error})",
                   ErrorCodeName(result.Error()));
    }

    Remember(line);
}

void ShellConsole::Suggest(StringView text, Array<String>& out) noexcept {
    const config::ConfigContext* context = Context();
    text = text.TrimAsciiStart();
    if (context == nullptr || text.IsEmpty() || HasConsoleSeparator(text)) {
        return;
    }

    Array<StringView> names(allocator_);
    Result<void> listed = context->FindConsoleNames(text, names);
    const usize count = math::Min(names.Size(), MaxConsoleSuggestions);
    for (usize index = 0; listed && index < count; ++index) {
        listed = AppendCopy(names[index], out);
    }

    if (!listed) {
        Log::Warning(LogEditorFramework, "The console suggestions could not be listed ({Error})",
                     ErrorCodeName(listed.Error()));
    }
}

void ShellConsole::ListHistory(Array<String>& out) const noexcept {
    for (const String& line : history_.Lines()) {
        if (auto added = AppendCopy(line.View(), out); !added) {
            Log::Warning(LogEditorFramework, "The console history could not be listed ({Error})",
                         ErrorCodeName(added.Error()));
            return;
        }
    }
}

} // namespace rocks::editor
