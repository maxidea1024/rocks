#include "LevelBakeDirectory.h"

#include "IgnisAllocator.h"

#include <Core/Guid.h>
#include <Core/Text/StringBuilder.h>

namespace rocks::detail {

Result<String> LevelBakeDirectory(StringView intermediateDirectory, AssetId level) noexcept {
    return TryFormat(IgnisAllocator(), "{}/Ignis/{}", intermediateDirectory, level.value);
}

} // namespace rocks::detail
