#include <Renderer/InstanceCullLists.h>

#include <Core/Math/MathUtility.h>
#include <Platform/PlatformMath.h>
#include <Renderer/GpuScene.h>
#include <Renderer/RenderScene.h>
#include <RendererShaders/RendererShaderTypes.h>

namespace rocks::render {

namespace {

// InstanceIndices에 둔 항목의 범위다. 입자 묶음은 많아야 하나다(27.10절).
ElementRange ListEntriesOf(const InstanceBatch& batch) noexcept {
    if (batch.particleDraw == NoParticleDraw) {
        return ElementRange{batch.offset, batch.count};
    }

    return batch.listEntry == NoBatchListEntry ? ElementRange{} : ElementRange{batch.listEntry, 1};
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
            const ElementRange entries = ListEntriesOf(batch);
            add(entries.first, entries.count);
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
            const ElementRange entries = ListEntriesOf(batch);
            for (uint32 index = 0; index < entries.count; ++index) {
                starts[entries.first - range.begin + index] = entries.first;
            }
        }
    }

    for (const TerrainDrawItem& item : terrainItems) {
        if (item.listEntry != NoTerrainListEntry) {
            starts[item.listEntry - range.begin] = item.listEntry;
        }
    }
}

void FillInstanceCullCandidates(const RenderScene& scene, const GpuScene& gpuScene,
                                const DrawRows& rows, Span<uint32> out) noexcept {
    uint32 candidate = 0;
    for (const uint32 row : rows.rows) {
        const uint32 always = scene.OcclusionExempt(row) ? InstanceCullAlwaysVisibleBit : 0u;
        const RenderInstanceGroup* group = scene.InstanceGroup(row);
        if (group == nullptr) {
            const uint32 gpuRow = gpuScene.GpuRowOf(row);
            out[candidate++] =
                gpuRow == NoGpuSceneRow ? InstanceCullAlwaysVisibleBit : gpuRow | always;
            continue;
        }

        const ElementRange held = gpuScene.GroupRowsOf(row);
        ForEachDrawnChunk(*group, rows.instances, row, [&](uint32 chunk, uint32, uint64) noexcept {
            // 후보 목록은 점유한 자리 모두다(CandidatesOfRow와 같은 번호).
            for (uint64 left = group->OccupiedMask(chunk); left != 0; left &= left - 1) {
                const uint32 slot =
                    chunk * InstanceChunkSlots +
                    static_cast<uint32>(platform::PlatformMath::CountTrailingZeros64(left));
                out[candidate++] =
                    slot < held.count ? (held.first + slot) | always : InstanceCullAlwaysVisibleBit;
            }
        });
    }
}

} // namespace rocks::render
