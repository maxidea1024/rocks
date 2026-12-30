#include "CollectLevelStatistics.h"

#include "../IgnisAllocator.h"

#include <Core/Algorithms.h>
#include <Ignis/BakeExtractResult.h>
#include <Ignis/BakedVolumeParts.h>
#include <IgnisCore/Backend/BakeResultFile.h>

namespace rocks::bake_session {

namespace CollectLevelStatistics_cpp {

namespace {

constexpr uint32 LevelShift = 32;

// Level마다 atlas를 가진 셀을 센다. levels는 publishLevels 순서다.
Result<void> CountStreamingCells(Span<const BakedLightmapAtlas> atlases,
                                 Span<LightBakeLevelStatistics> levels) noexcept {
    // (Level, 묶음)이다.
    Array<uint64> groups(detail::IgnisAllocator());
    if (auto reserved = groups.TryReserve(atlases.Size()); !reserved) {
        return reserved;
    }

    for (const BakedLightmapAtlas& atlas : atlases) {
        if (atlas.size.group != 0) {
            (void)groups.TryPushBack((uint64{atlas.level} << LevelShift) | atlas.size.group);
        }
    }

    algo::Sort(groups.View());
    for (usize index = 0; index < groups.Size(); ++index) {
        if (index == 0 || groups[index] != groups[index - 1]) {
            ++levels[static_cast<usize>(groups[index] >> LevelShift)].streamingCells;
        }
    }

    return Result<void>::Success();
}

} // namespace

} // namespace CollectLevelStatistics_cpp

Result<void> CollectLevelStatistics(const BakeExtractResult& extracted,
                                    const ignis::BakeResultFile& result,
                                    Span<const BakedLightmapAtlas> atlases,
                                    Span<const BakedLightmapEntry> entries,
                                    const BakedVolumeParts& volume,
                                    Array<LightBakeLevelStatistics>& out) noexcept {
    const usize allocationCount = extracted.scene.allocations.Size();
    if ((entries.IsEmpty() && volume.IsEmpty()) || entries.Size() != allocationCount ||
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

    if (auto counted = CollectLevelStatistics_cpp::CountStreamingCells(
            atlases, out.View().Slice(first, extracted.publishLevels.Size()));
        !counted) {
        return counted;
    }

    for (const BakedVolumePart& part : volume.parts) {
        LightBakeLevelStatistics& level = out[first + part.level];
        level.volumeBricks += part.brickCount;
        level.volumeBytes += part.LayerBytes() + (part.isMain ? volume.mainIndirection.Size() : 0);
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
