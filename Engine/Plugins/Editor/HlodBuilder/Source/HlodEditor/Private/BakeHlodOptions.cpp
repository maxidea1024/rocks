#include "BakeHlodOptions.h"

#include <Core/Text/NumberText.h>

namespace rocks {

namespace {

constexpr uint32 MaxBakeHlodWaitSeconds = 86'400;
constexpr uint32 BakeHlodMillisecondsPerSecond = 1'000;

// 두 번 주면 거짓이다.
bool ReadBakeHlodFlag(bool& flag) noexcept {
    const bool isFirst = !flag;
    flag = true;
    return isFirst;
}

bool ReadBakeHlodWait(StringView value, uint32& milliseconds) noexcept {
    auto seconds = TryParseUInt32(value);
    if (!seconds || seconds.Value() > MaxBakeHlodWaitSeconds) {
        return false;
    }

    milliseconds = seconds.Value() * BakeHlodMillisecondsPerSecond;
    return true;
}

} // namespace

bool ReadBakeHlodOptions(Span<const StringView> args, BakeHlodOptions& out,
                         StringView& problem) noexcept {
    bool hasWait = false;
    for (const StringView argument : args) {
        problem = argument;
        const CommandProgressArgument progress =
            ParseCommandProgressArgument(argument, out.progress);
        if (progress == CommandProgressArgument::Consumed) {
            continue;
        }

        bool isValid = false;
        StringView name;
        StringView value;
        if (progress == CommandProgressArgument::Invalid) {
            return false;
        }

        if (argument == "--force") {
            isValid = ReadBakeHlodFlag(out.isForced);
        } else if (argument == "--discard") {
            isValid = ReadBakeHlodFlag(out.isDiscarding);
        } else if (argument == "--check") {
            isValid = ReadBakeHlodFlag(out.isChecking);
        } else if (argument == "--delete") {
            isValid = ReadBakeHlodFlag(out.isDeleting);
        } else if (argument.Split("=", name, value, StringComparison::CaseSensitive)) {
            if (name == "--level") {
                isValid = out.level.IsEmpty() && !value.IsEmpty();
                out.level = value;
            } else if (name == "--wait") {
                isValid =
                    ReadBakeHlodFlag(hasWait) && ReadBakeHlodWait(value, out.waitMilliseconds);
            }
        }

        if (!isValid) {
            return false;
        }
    }

    problem = out.level.IsEmpty() ? StringView("--level is missing") : StringView();
    if ((out.isDeleting || out.isChecking) && (out.isForced || out.isDiscarding)) {
        problem = "--check and --delete cannot be used with --force or --discard";
    } else if (out.isDeleting && out.isChecking) {
        problem = "--check cannot be used with --delete";
    }

    return problem.IsEmpty();
}

} // namespace rocks
