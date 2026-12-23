#include "FindPublishLevel.h"

#include <Ignis/BakeExtractResult.h>
#include <IgnisCore/Backend/BakeWorkUnit.h>

namespace rocks::bake_publish {

uint32 FindPublishLevel(const BakeExtractResult& extracted,
                        const BakeTargetLevel& target) noexcept {
    const AssetId owner = target.levelInstance == Guid{} ? target.level : extracted.mainLevel;
    for (uint32 level = 0; level < extracted.publishLevels.Size(); ++level) {
        if (extracted.publishLevels[level] == owner) {
            return level;
        }
    }

    return ignis::BakeNoIndex;
}

} // namespace rocks::bake_publish
