#include <Renderer/InstanceCullLists.h>

#include <Core/Math/MathUtility.h>

namespace rocks::render {

InstanceCullRange FindInstanceCullRange(Span<const Span<const InstanceBatch>> lists,
                                        Span<const TerrainDrawItem> terrainItems) noexcept {
    InstanceCullRange range;
    uint32 end = 0;
    const auto add = [&range, &end](uint32 offset, uint32 count) noexcept {
        if (count == 0) {
            return;
        }

        range.begin = range.covered == 0 ? offset : math::Min(range.begin, offset);
        end = math::Max(end, offset + count);
        range.covered += count;
    };
    for (const Span<const InstanceBatch>& list : lists) {
        for (const InstanceBatch& batch : list) {
            add(batch.offset, batch.count);
        }
    }

    for (const TerrainDrawItem& item : terrainItems) {
        if (item.listEntry != NoTerrainListEntry) {
            add(item.listEntry, 1);
        }
    }

    range.count = end - range.begin;
    return range;
}

void FillInstanceCullStarts(const InstanceCullRange& range,
                            Span<const Span<const InstanceBatch>> lists,
                            Span<const TerrainDrawItem> terrainItems,
                            Span<uint32> starts) noexcept {
    for (const Span<const InstanceBatch>& list : lists) {
        for (const InstanceBatch& batch : list) {
            for (uint32 index = 0; index < batch.count; ++index) {
                starts[batch.offset - range.begin + index] = batch.offset;
            }
        }
    }

    for (const TerrainDrawItem& item : terrainItems) {
        if (item.listEntry != NoTerrainListEntry) {
            starts[item.listEntry - range.begin] = item.listEntry;
        }
    }
}

} // namespace rocks::render
