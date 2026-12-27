// 지형 명령의 인자 읽기(Docs/Design/Terrain 8.9.8절 명령줄).
#include "TerrainCommandOptions.h"

namespace rocks {

namespace {

// 읽은 인자 하나의 결과다.
struct CommandArgument {
    // 옵션의 것이다.
    bool isRead = false;
    Optional<TerrainCommandUsage> wrong;
};

// `<key>=<value>`인 text를 pairs에 더한다. 오류: 할당 실패.
Result<Optional<TerrainCommandUsage>> ReadCommandPair(StringView name, StringView text,
                                                      Array<TerrainCommandPair>& pairs) noexcept {
    using Read = Result<Optional<TerrainCommandUsage>>;
    const auto refuse = [name](StringView reason) noexcept {
        return Read::Success(TerrainCommandUsage{.reason = reason, .argument = name});
    };
    TerrainCommandPair pair;
    if (!text.Split("=", pair.key, pair.value) || pair.key.IsEmpty() || pair.value.IsEmpty()) {
        return refuse("needs <layer>=<file>");
    }

    for (const TerrainCommandPair& given : pairs) {
        if (EqualsIgnoringAsciiCase(given.key, pair.key)) {
            return refuse("given twice for the same layer");
        }
    }

    auto added = pairs.TryPushBack(pair);
    return added ? Read::Success({}) : Read::Failure(added.Error());
}

// arg를 option에 읽는다. 오류: 할당 실패.
Result<CommandArgument> ReadCommandOption(StringView arg, TerrainCommandOption& option) noexcept {
    using Read = Result<CommandArgument>;
    const usize nameBytes = option.name.ByteCount();
    const bool isNamed = arg.StartsWith(option.name, StringComparison::CaseSensitive);
    const bool hasValue = isNamed && arg.ByteCount() > nameBytes;
    if (!isNamed || (hasValue && arg.Data()[nameBytes] != '=')) {
        return Read::Success({});
    }

    const auto refuse = [&option](StringView reason) noexcept {
        return Read::Success(
            {.isRead = true,
             .wrong = TerrainCommandUsage{.reason = reason, .argument = option.name}});
    };
    if (option.isGiven && option.pairs == nullptr) {
        return refuse("given twice");
    }

    option.isGiven = true;
    if (option.flag != nullptr) {
        *option.flag = true;
        return hasValue ? refuse("takes no value") : Read::Success({.isRead = true, .wrong = {}});
    }

    const StringView value =
        hasValue ? arg.SliceBytes(nameBytes + 1, arg.ByteCount() - nameBytes - 1) : StringView();
    if (value.IsEmpty()) {
        return refuse("needs a value");
    }

    if (option.pairs == nullptr) {
        *option.value = value;
        return Read::Success({.isRead = true, .wrong = {}});
    }

    const auto wrong = ReadCommandPair(option.name, value, *option.pairs);
    return wrong ? Read::Success({.isRead = true, .wrong = wrong.Value()})
                 : Read::Failure(wrong.Error());
}

} // namespace

Result<Optional<TerrainCommandUsage>>
ReadTerrainCommandOptions(Span<const StringView> args,
                          Span<TerrainCommandOption> options) noexcept {
    using Read = Result<Optional<TerrainCommandUsage>>;
    for (const StringView arg : args) {
        bool isRead = false;
        for (usize index = 0; index < options.Size() && !isRead; ++index) {
            const auto read = ReadCommandOption(arg, options[index]);
            if (!read) {
                return Read::Failure(read.Error());
            }

            if (read.Value().wrong) {
                return Read::Success(read.Value().wrong);
            }

            isRead = read.Value().isRead;
        }

        if (!isRead) {
            return Read::Success(
                TerrainCommandUsage{.reason = "unknown argument", .argument = arg});
        }
    }

    for (const TerrainCommandOption& option : options) {
        if (option.isRequired && !option.isGiven) {
            return Read::Success(
                TerrainCommandUsage{.reason = "missing argument", .argument = option.name});
        }
    }

    return Read::Success({});
}

} // namespace rocks
