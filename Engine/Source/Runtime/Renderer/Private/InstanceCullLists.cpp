#include <Renderer/InstanceCullLists.h>

#include <Core/Math/MathUtility.h>

namespace rocks::render {

namespace {

// InstanceIndices에 있는 항목 수다. 입자 묶음은 항목이 없다(53.13절 FU13).
uint32 ListEntryCount(const InstanceBatch& batch) noexcept {
    return batch.particleDraw == NoParticleDraw ? batch.count : 0u;
}

} // namespace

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
            add(batch.offset, ListEntryCount(batch));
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
            const uint32 entries = ListEntryCount(batch);
            for (uint32 index = 0; index < entries; ++index) {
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
