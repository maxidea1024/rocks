// build-navigation의 인자(Docs/Design/Navigation 14.12절).
#include "NavigationBuildOptions.h"

namespace rocks::editor {

Result<StringView> NavigationBuildOptions::Read(Span<const StringView> args) noexcept {
    constexpr StringView LevelPrefix = "--level=";
    levels.Clear();
    isCheck = false;
    for (const StringView arg : args) {
        if (arg == "--check") {
            isCheck = true;
            continue;
        }

        if (!arg.StartsWith(LevelPrefix, StringComparison::CaseSensitive) ||
            arg.ByteCount() == LevelPrefix.ByteCount()) {
            return Result<StringView>::Success(arg);
        }

        const StringView path =
            arg.SliceBytes(LevelPrefix.ByteCount(), arg.ByteCount() - LevelPrefix.ByteCount());
        bool isListed = false;
        for (const StringView listed : levels) {
            isListed = isListed || listed == path;
        }

        if (isListed) {
            continue;
        }

        if (auto added = levels.TryPushBack(path); !added) {
            return Result<StringView>::Failure(added.Error());
        }
    }

    return Result<StringView>::Success(StringView());
}

} // namespace rocks::editor
