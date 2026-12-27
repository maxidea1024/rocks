#include "LevelMeshBatchArguments.h"

#include <AssetCommandlets/AssetCommandletSupport.h>

namespace rocks::commandlet_host {

namespace LevelMeshBatchArguments_cpp {

namespace {

struct TextOption {
    StringView name;
    StringView LevelMeshBatchArguments::* value;
};

constexpr TextOption TextOptions[] = {{"--level", &LevelMeshBatchArguments::level},
                                      {"--prefab", &LevelMeshBatchArguments::prefab},
                                      {"--update-of", &LevelMeshBatchArguments::updateOf},
                                      {"--project", &LevelMeshBatchArguments::project},
                                      {"--wait", &LevelMeshBatchArguments::wait}};

// `--이름=값` 하나를 읽는다. 모르는 이름, 빈 값, 두 번째 값이면 거짓이다.
bool ReadTextOption(StringView argument, LevelMeshBatchArguments& out) noexcept {
    StringView name;
    StringView value;
    if (!argument.Split("=", name, value, StringComparison::CaseSensitive) || value.IsEmpty()) {
        return false;
    }

    for (const TextOption& option : TextOptions) {
        if (option.name != name) {
            continue;
        }

        StringView& target = out.*option.value;
        if (!target.IsEmpty()) {
            return false;
        }

        target = value;
        return true;
    }

    return false;
}

} // namespace

} // namespace LevelMeshBatchArguments_cpp

bool ParseLevelMeshBatchArguments(Span<const StringView> args,
                                  LevelMeshBatchArguments& out) noexcept {
    using namespace LevelMeshBatchArguments_cpp;
    if (args.Size() == 1 && args[0] == "--help") {
        out.isHelp = true;
        return true;
    }

    for (const StringView argument : args) {
        if (argument == "--check" && !out.isCheck) {
            out.isCheck = true;
            continue;
        }

        if (argument == "--force" && !out.isForced) {
            out.isForced = true;
            continue;
        }

        if (!ReadTextOption(argument, out)) {
            return false;
        }
    }

    uint32 waitMilliseconds = 0;
    if (!ParseWaitMilliseconds(out.wait, waitMilliseconds)) {
        return false;
    }

    // 레벨과 prefab의 짝이나 --update-of 가운데 하나다.
    return !(out.isCheck && out.isForced) && out.level.IsEmpty() == out.prefab.IsEmpty() &&
           out.level.IsEmpty() != out.updateOf.IsEmpty();
}

} // namespace rocks::commandlet_host
