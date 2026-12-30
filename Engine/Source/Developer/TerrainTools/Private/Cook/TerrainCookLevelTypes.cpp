#include "TerrainCookLevelTypes.h"

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <AssetDatabase/AssetIndex.h>
#include <Core/Text/StringBuilder.h>
#include <Core/Text/StringView.h>
#include <LevelAssetsEditor/LevelAssetsEditor.h>

namespace rocks::terrain_tools {

namespace {

// 레벨의 타입 태그가 쓰는 Guid 표기의 글자 수다.
constexpr usize CookedTypeTextBytes = 36;

} // namespace

Result<bool> CookedLevelHasType(const AssetIndexEntry& level, const Guid& type) noexcept {
    char storage[CookedTypeTextBytes];
    FixedStringBuilder text{Span<char>(storage)};
    if (auto formatted = text.TryAppendFormat("{}", type); !formatted) {
        return Result<bool>::Failure(formatted.Error());
    }

    for (const PackageTag& tag : level.tags) {
        if (tag.key.View() == LevelBodyTypeTagKey && tag.value.View() == text.View()) {
            return Result<bool>::Success(true);
        }
    }

    return Result<bool>::Success(false);
}

} // namespace rocks::terrain_tools

#endif // ROCKS_WITH_EDITOR_DATA
