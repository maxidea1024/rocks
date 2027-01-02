#include <LevelAssetsEditor/LevelBakeDirectory.h>

#include "LevelAssetsEditorAllocator.h"

#include <Core/Guid.h>
#include <Core/Text/StringBuilder.h>

namespace rocks {

Result<String> LevelBakeDirectory(StringView intermediateDirectory, AssetId level) noexcept {
    return TryFormat(detail::LevelAssetsEditorAllocator(), "{}/Ignis/{}", intermediateDirectory,
                     level.value);
}

} // namespace rocks
