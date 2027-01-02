#include "PlantExportArguments.h"

#include <AssetCommandlets/AssetCommandletSupport.h>

namespace rocks::plant {

namespace {

// 한 번만 적는 글이다. 빈 값과 두 번째 값은 거짓이다.
bool SetOnce(StringView value, StringView& out) noexcept {
    const bool isFirst = out.IsEmpty() && !value.IsEmpty();
    out = value;
    return isFirst;
}

bool SetOnce(bool& out) noexcept {
    const bool isFirst = !out;
    out = true;
    return isFirst;
}

bool ReadOption(StringView argument, PlantExportArguments& out) noexcept {
    if (argument == "--force") {
        return SetOnce(out.isForced);
    }

    if (argument == "--check") {
        return SetOnce(out.isCheck);
    }

    StringView name;
    StringView value;
    if (!argument.Split("=", name, value, StringComparison::CaseSensitive)) {
        return false;
    }

    if (name == "--project") {
        return SetOnce(value, out.project);
    }

    return name == "--wait" && SetOnce(value, out.wait);
}

} // namespace

Result<bool> ParsePlantExportArguments(Span<const StringView> args,
                                       PlantExportArguments& out) noexcept {
    if (args.Size() == 1 && args[0] == "--help") {
        out.isHelp = true;
        return Result<bool>::Success(true);
    }

    for (const StringView argument : args) {
        if (argument.StartsWith("--", StringComparison::CaseSensitive)) {
            if (!ReadOption(argument, out)) {
                return Result<bool>::Success(false);
            }

            continue;
        }

        if (argument.IsEmpty()) {
            return Result<bool>::Success(false);
        }

        if (auto added = out.sources.TryPushBack(argument); !added) {
            return Result<bool>::Failure(added.Error());
        }
    }

    uint32 waitMilliseconds = 0;
    return Result<bool>::Success(!out.sources.IsEmpty() && commandlet_host::ParseWaitMilliseconds(
                                                               out.wait, waitMilliseconds));
}

} // namespace rocks::plant
