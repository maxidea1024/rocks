#include "ClipRetargetArguments.h"

#include <AssetCommandlets/AssetCommandletSupport.h>

namespace rocks::commandlet_host {

namespace ClipRetargetArguments_cpp {

namespace {

// `--profile=none`은 아무 프로필도 켜지 않는다. Name이 될 수 없는 글이라 프로필의 이름과 겹치지
// 않는다.
constexpr StringView NoProfiles = "none";

struct TextOption {
    StringView name;
    StringView ClipRetargetArguments::* value;
};

constexpr TextOption TextOptions[] = {{"--retarget", &ClipRetargetArguments::retarget},
                                      {"--source-mesh", &ClipRetargetArguments::sourceMesh},
                                      {"--target-mesh", &ClipRetargetArguments::targetMesh},
                                      {"--folder", &ClipRetargetArguments::folder},
                                      {"--prefix", &ClipRetargetArguments::prefix},
                                      {"--suffix", &ClipRetargetArguments::suffix},
                                      {"--replace-from", &ClipRetargetArguments::replaceFrom},
                                      {"--replace-to", &ClipRetargetArguments::replaceTo},
                                      {"--project", &ClipRetargetArguments::project},
                                      {"--wait", &ClipRetargetArguments::wait}};

struct ListOption {
    StringView name;
    Array<StringView> ClipRetargetArguments::* values;
};

constexpr ListOption ListOptions[] = {{"--profile", &ClipRetargetArguments::profiles},
                                      {"--game-value", &ClipRetargetArguments::gameValues}};

struct FlagOption {
    StringView name;
    bool ClipRetargetArguments::* value;
};

constexpr FlagOption FlagOptions[] = {{"--keep-all-bones", &ClipRetargetArguments::keepsAllBones},
                                      {"--overwrite", &ClipRetargetArguments::overwrites},
                                      {"--check", &ClipRetargetArguments::isCheck}};

// 두 번 적은 플래그는 거짓이다. 플래그가 아니면 isFlag가 거짓이다.
bool ReadFlag(StringView argument, ClipRetargetArguments& out, bool& isFlag) noexcept {
    for (const FlagOption& option : FlagOptions) {
        if (option.name == argument) {
            isFlag = true;
            bool& value = out.*option.value;
            const bool isFirst = !value;
            value = true;
            return isFirst;
        }
    }

    isFlag = false;
    return true;
}

// `--이름=값` 하나를 읽는다. 모르는 이름, 빈 값, 한 번만 적는 옵션의 두 번째 값이면 거짓이다.
Result<bool> ReadValue(StringView argument, ClipRetargetArguments& out) noexcept {
    StringView name;
    StringView value;
    if (!argument.Split("=", name, value, StringComparison::CaseSensitive) || value.IsEmpty()) {
        return Result<bool>::Success(false);
    }

    for (const TextOption& option : TextOptions) {
        if (option.name == name) {
            StringView& target = out.*option.value;
            const bool isFirst = target.IsEmpty();
            target = value;
            return Result<bool>::Success(isFirst);
        }
    }

    for (const ListOption& option : ListOptions) {
        if (option.name == name) {
            auto added = (out.*option.values).TryPushBack(value);
            return added ? Result<bool>::Success(true) : Result<bool>::Failure(added.Error());
        }
    }

    return Result<bool>::Success(false);
}

// `--profile=none`을 disablesProfiles로 바꾼다. 다른 프로필과 함께 적었으면 거짓이다.
bool ReadNoProfiles(ClipRetargetArguments& out) noexcept {
    for (const StringView profile : out.profiles) {
        if (EqualsIgnoringAsciiCase(profile, NoProfiles)) {
            out.disablesProfiles = true;
        }
    }

    if (!out.disablesProfiles) {
        return true;
    }

    const bool isAlone = out.profiles.Size() == 1;
    out.profiles.Clear();
    return isAlone;
}

} // namespace

} // namespace ClipRetargetArguments_cpp

Result<bool> ParseClipRetargetArguments(Span<const StringView> args,
                                        ClipRetargetArguments& out) noexcept {
    using namespace ClipRetargetArguments_cpp;
    if (args.Size() == 1 && args[0] == "--help") {
        out.isHelp = true;
        return Result<bool>::Success(true);
    }

    for (const StringView argument : args) {
        if (!argument.StartsWith("--", StringComparison::CaseSensitive)) {
            if (argument.IsEmpty()) {
                return Result<bool>::Success(false);
            }

            if (auto added = out.sources.TryPushBack(argument); !added) {
                return Result<bool>::Failure(added.Error());
            }

            continue;
        }

        bool isFlag = false;
        if (!ReadFlag(argument, out, isFlag)) {
            return Result<bool>::Success(false);
        }

        if (isFlag) {
            continue;
        }

        auto read = ReadValue(argument, out);
        if (!read || !read.Value()) {
            return read;
        }
    }

    uint32 waitMilliseconds = 0;
    const bool hasAssets = !out.retarget.IsEmpty() && !out.sourceMesh.IsEmpty() &&
                           !out.targetMesh.IsEmpty() && !out.sources.IsEmpty();
    const bool canReplace = out.replaceTo.IsEmpty() || !out.replaceFrom.IsEmpty();
    return Result<bool>::Success(hasAssets && canReplace && ReadNoProfiles(out) &&
                                 ParseWaitMilliseconds(out.wait, waitMilliseconds));
}

} // namespace rocks::commandlet_host
