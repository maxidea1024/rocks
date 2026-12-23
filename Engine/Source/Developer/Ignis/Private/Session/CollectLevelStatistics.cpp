#include "CollectLevelStatistics.h"

#include "../IgnisAllocator.h"

#include <Ignis/BakeExtractResult.h>
#include <IgnisCore/Backend/BakeResultFile.h>

namespace rocks::bake_session {

Result<void> CollectLevelStatistics(const BakeExtractResult& extracted,
                                    const ignis::BakeResultFile& result,
                                    Span<const BakedLightmapAtlas> atlases,
                                    Span<const BakedLightmapEntry> entries,
                                    Array<LightBakeLevelStatistics>& out) noexcept {
    const usize allocationCount = extracted.scene.allocations.Size();
    if (entries.IsEmpty() || entries.Size() != allocationCount ||
        result.allocations.Size() != allocationCount) {
        return Result<void>::Success();
    }

    // 물체 하나가 LOD마다 할당을 가진다.
    Array<bool> isCounted(detail::IgnisAllocator());
    if (auto sized = isCounted.TryResize(extracted.bakedObjects.Size()); !sized) {
        return sized;
    }

    const usize first = out.Size();
    for (const AssetId& level : extracted.publishLevels) {
        LightBakeLevelStatistics statistics;
        statistics.level = level;
        if (auto pushed = out.TryPushBack(statistics); !pushed) {
            return pushed;
        }
    }

    for (const BakedLightmapAtlas& atlas : atlases) {
        LightBakeLevelStatistics& level = out[first + atlas.level];
        const uint64 texels = uint64{atlas.size.width} * atlas.size.height;
        if (texels > uint64{level.largestAtlasWidth} * level.largestAtlasHeight) {
            level.largestAtlasWidth = atlas.size.width;
            level.largestAtlasHeight = atlas.size.height;
        }

        ++level.atlases;
        level.atlasTexels += texels;
    }

    for (usize index = 0; index < allocationCount; ++index) {
        const BakedLightmapEntry& entry = entries[index];
        LightBakeLevelStatistics& level = out[first + entry.level];
        const uint64 resolution = extracted.scene.allocations[index].resolution;
        if (entry.atlas != ignis::BakeNoIndex) {
            level.usedTexels += resolution * resolution;
        }

        level.coveredTexels += result.allocations[index].coveredTexels;
        level.invalidTexels += result.allocations[index].invalidTexels;
        bool& isObjectCounted = isCounted[extracted.allocationObjects[index]];
        level.objects += isObjectCounted ? 0 : 1;
        isObjectCounted = true;
    }

    return Result<void>::Success();
}

} // namespace rocks::bake_session
