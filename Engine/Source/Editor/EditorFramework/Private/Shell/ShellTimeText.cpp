#include "ShellTimeText.h"

#include <Localization/Loc.h>

namespace rocks::editor {

namespace {

constexpr TextLiteral ShellTimeFormatText =
    Loc("Shell.TimeFormat", "{When, date, medium} {When, time, short}",
        {.note = "Date and time of a file or project, for example when it was last opened."});

} // namespace

Text MakeShellTimeText(DateTime utc) noexcept {
    return ShellTimeFormatText.Format({{"When", utc}});
}

} // namespace rocks::editor
