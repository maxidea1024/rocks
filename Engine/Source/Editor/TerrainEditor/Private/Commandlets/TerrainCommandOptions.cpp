// 지형 명령의 인자 읽기(Docs/Design/Terrain 8.9.8절 명령줄).
#include "TerrainCommandOptions.h"

namespace rocks {

namespace {

// arg를 option에 읽는다. option의 인자가 아니면 거짓이다. 틀렸으면 까닭을 wrong에 담는다.
bool ReadCommandOption(StringView arg, TerrainCommandOption& option,
                       Optional<TerrainCommandUsage>& wrong) noexcept {
    const usize nameBytes = option.name.ByteCount();
    if (!arg.StartsWith(option.name, StringComparison::CaseSensitive)) {
        return false;
    }

    const bool hasValue = arg.ByteCount() > nameBytes;
    if (hasValue && arg.Data()[nameBytes] != '=') {
        return false;
    }

    if (option.isGiven) {
        wrong = TerrainCommandUsage{.reason = "given twice", .argument = option.name};
        return true;
    }

    option.isGiven = true;
    if (option.flag != nullptr) {
        *option.flag = true;
        if (hasValue) {
            wrong = TerrainCommandUsage{.reason = "takes no value", .argument = option.name};
        }

        return true;
    }

    const StringView value =
        hasValue ? StringView(arg.Data() + nameBytes + 1, arg.ByteCount() - nameBytes - 1)
                 : StringView();
    *option.value = value;
    if (value.IsEmpty()) {
        wrong = TerrainCommandUsage{.reason = "needs a value", .argument = option.name};
    }

    return true;
}

} // namespace

Optional<TerrainCommandUsage>
ReadTerrainCommandOptions(Span<const StringView> args,
                          Span<TerrainCommandOption> options) noexcept {
    Optional<TerrainCommandUsage> wrong;
    for (const StringView arg : args) {
        bool isRead = false;
        for (usize index = 0; index < options.Size() && !isRead; ++index) {
            isRead = ReadCommandOption(arg, options[index], wrong);
        }

        if (!isRead) {
            return TerrainCommandUsage{.reason = "unknown argument", .argument = arg};
        }

        if (wrong) {
            return wrong;
        }
    }

    for (const TerrainCommandOption& option : options) {
        if (option.isRequired && !option.isGiven) {
            return TerrainCommandUsage{.reason = "missing argument", .argument = option.name};
        }
    }

    return wrong;
}

} // namespace rocks
