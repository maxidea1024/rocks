#include "BakeLightingArguments.h"

#include <AssetCommandlets/AssetCommandletSupport.h>
#include <Core/Text/NumberText.h>

namespace rocks::commandlet_host {

namespace BakeLightingArguments_cpp {

namespace {

struct BackendName {
    StringView name;
    LightBakeBackend value;
};

constexpr BackendName BackendNames[] = {{"Auto", LightBakeBackend::Auto},
                                        {"Cpu", LightBakeBackend::Cpu},
                                        {"Gpu", LightBakeBackend::Gpu}};

struct QualityName {
    StringView name;
    LightBakeQuality value;
};

constexpr QualityName QualityNames[] = {{"Preview", LightBakeQuality::Preview},
                                        {"Medium", LightBakeQuality::Medium},
                                        {"High", LightBakeQuality::High},
                                        {"Production", LightBakeQuality::Production}};

// 이름이 표에 있으면 out에 넣는다. 이미 값이 있거나 모르는 이름이면 거짓이다.
template <class Names, class T>
bool ReadName(StringView text, const Names& names, Optional<T>& out) noexcept {
    if (out.HasValue()) {
        return false;
    }

    for (const auto& known : names) {
        if (known.name == text) {
            out = known.value;
            return true;
        }
    }

    return false;
}

// 쉼표로 이은 레벨을 out에 더한다. 빈 칸이나 같은 레벨이 있으면 거짓이다.
Result<bool> ReadLevels(StringView text, Array<StringView>& out) noexcept {
    if (!out.IsEmpty()) {
        return Result<bool>::Success(false);
    }

    StringView rest = text;
    bool hasMore = true;
    while (hasMore) {
        StringView level;
        StringView after;
        hasMore = rest.Split(",", level, after, StringComparison::CaseSensitive);
        if (!hasMore) {
            level = rest;
        }

        if (level.IsEmpty() || out.Contains(level)) {
            return Result<bool>::Success(false);
        }

        if (auto pushed = out.TryPushBack(level); !pushed) {
            return Result<bool>::Failure(pushed.Error());
        }

        rest = after;
    }

    return Result<bool>::Success(true);
}

bool ReadFlag(bool& flag) noexcept {
    const bool isFirst = !flag;
    flag = true;
    return isFirst;
}

bool ReadText(StringView value, StringView& out) noexcept {
    if (value.IsEmpty() || !out.IsEmpty()) {
        return false;
    }

    out = value;
    return true;
}

// `--이름=값` 하나를 읽는다. 모르는 이름이거나 값이 잘못되면 거짓이다.
Result<bool> ReadOption(StringView name, StringView value, BakeLightingArguments& out) noexcept {
    if (name == "--level") {
        return ReadLevels(value, out.levels);
    }

    if (name == "--only-levels") {
        return ReadLevels(value, out.onlyLevels);
    }

    bool isValid = false;
    if (name == "--project") {
        isValid = ReadText(value, out.project);
    } else if (name == "--wait") {
        uint32 milliseconds = 0;
        isValid = ParseWaitMilliseconds(value, milliseconds) && ReadText(value, out.wait);
    } else if (name == "--out-only") {
        isValid = ReadText(value, out.outputDirectory);
    } else if (name == "--quality") {
        isValid = ReadName(value, QualityNames, out.overrides.quality);
    } else if (name == "--backend") {
        isValid = ReadName(value, BackendNames, out.overrides.backend);
    } else if (name == "--seed") {
        auto seed = TryParseUInt64(value);
        isValid = seed && !out.overrides.seed.HasValue();
        if (isValid) {
            out.overrides.seed = seed.Value();
        }
    } else if (name == "--threads") {
        auto threads = TryParseUInt32(value);
        isValid = threads && threads.Value() != 0 && out.threads == 0;
        if (isValid) {
            out.threads = threads.Value();
        }
    } else if (name == "--memory-budget-mib") {
        auto budget = TryParseInt32(value);
        isValid = budget && budget.Value() > 0 && !out.overrides.cpuMemoryBudgetMiB.HasValue();
        if (isValid) {
            out.overrides.cpuMemoryBudgetMiB = budget.Value();
        }
    }

    return Result<bool>::Success(isValid);
}

} // namespace

} // namespace BakeLightingArguments_cpp

Result<bool> ParseBakeLightingArguments(Span<const StringView> args, BakeLightingArguments& out,
                                        StringView& problem) noexcept {
    using namespace BakeLightingArguments_cpp;
    if (args.Size() == 1 && args[0] == "--help") {
        out.isHelp = true;
        return Result<bool>::Success(true);
    }

    for (const StringView argument : args) {
        const CommandProgressArgument progress =
            ParseCommandProgressArgument(argument, out.progress);
        if (progress == CommandProgressArgument::Consumed) {
            continue;
        }

        problem = argument;
        if (progress == CommandProgressArgument::Invalid) {
            return Result<bool>::Success(false);
        }

        auto isValid = Result<bool>::Success(false);
        StringView name;
        StringView value;
        if (argument == "--no-denoise") {
            isValid = Result<bool>::Success(ReadFlag(out.overrides.disableDenoise));
        } else if (argument == "--if-stale") {
            isValid = Result<bool>::Success(ReadFlag(out.isOnlyIfStale));
        } else if (argument == "--keep-intermediate") {
            isValid = Result<bool>::Success(ReadFlag(out.isKeepingIntermediate));
        } else if (argument.Split("=", name, value, StringComparison::CaseSensitive)) {
            isValid = ReadOption(name, value, out);
        }

        if (!isValid || !isValid.Value()) {
            return isValid;
        }
    }

    if (out.levels.IsEmpty()) {
        problem = "--level is missing";
        return Result<bool>::Success(false);
    }

    for (const StringView level : out.onlyLevels) {
        if (!out.levels.Contains(level)) {
            problem = "--only-levels names a level that --level does not open";
            return Result<bool>::Success(false);
        }
    }

    // 게시하지 않으면 견줄 자료를 바꾸지 않으므로 뜻이 없다.
    if (out.isOnlyIfStale && !out.outputDirectory.IsEmpty()) {
        problem = "--if-stale cannot be used with --out-only";
        return Result<bool>::Success(false);
    }

    problem = {};
    return Result<bool>::Success(true);
}

} // namespace rocks::commandlet_host
