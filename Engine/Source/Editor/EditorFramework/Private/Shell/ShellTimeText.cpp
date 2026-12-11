#include "ShellTimeText.h"

#include <EditorFramework/EditorFrameworkLog.h>

#include <Core/Diagnostics/Log.h>
#include <Core/Text/StringBuilder.h>

namespace rocks::editor {

namespace {

// 0 채움 두 자리 수의 경계다(이보다 작으면 앞에 "0").
constexpr int32 ShellTimeTwoDigitLimit = 10;

// 두 자리 0 채움 수를 붙인다.
Result<void> AppendShellTwoDigits(StringBuilderBase& out, int32 value) noexcept {
    if (value < ShellTimeTwoDigitLimit) {
        if (auto zero = out.TryAppend("0"); !zero) {
            return zero;
        }
    }

    return out.TryAppendFormat("{}", value);
}

// time을 분까지 "yyyy-mm-dd hh:mm"으로 붙인다.
Result<void> AppendShellMinute(StringBuilderBase& out, DateTime time) noexcept {
    Result<void> built = out.TryAppendFormat("{}-", time.Year());
    if (built) {
        built = AppendShellTwoDigits(out, time.Month());
    }

    if (built) {
        built = out.TryAppend("-");
    }

    if (built) {
        built = AppendShellTwoDigits(out, time.Day());
    }

    if (built) {
        built = out.TryAppend(" ");
    }

    if (built) {
        built = AppendShellTwoDigits(out, time.Hour());
    }

    if (built) {
        built = out.TryAppend(":");
    }

    if (built) {
        built = AppendShellTwoDigits(out, time.Minute());
    }

    return built;
}

} // namespace

Result<void> AppendShellLocalMinute(StringBuilderBase& out, DateTime utc) noexcept {
    auto local = utc.TryToLocal();
    if (local) {
        return AppendShellMinute(out, local.Value());
    }

    Log::Warning(LogEditorFramework,
                 "A time could not be converted to local time ({Error}); it is shown in UTC",
                 ErrorCodeName(local.Error()));
    if (auto built = AppendShellMinute(out, utc); !built) {
        return built;
    }

    return out.TryAppend(" UTC");
}

} // namespace rocks::editor
