#include <Renderer/RadiaTerrain.h>

#include <Core/Hash/TypeHash.h>
#include <Renderer/RenderMaterialTable.h>
#include <Renderer/RenderTerrainTable.h>
#include <Renderer/TerrainDraws.h>
#include <Renderer/TerrainFieldScene.h>

namespace rocks::render {

Result<void> BuildRadiaTerrains(const TerrainFieldScene& fields, const RenderTerrainTable& table,
                                const RenderMaterialTable& materials,
                                Array<RadiaTerrain>& out) noexcept {
    out.Clear();
    if (auto reserved = out.TryEnsureCapacity(fields.Entries().Size()); !reserved) {
        return reserved;
    }

    for (const TerrainFieldEntry& entry : fields.Entries()) {
        if (!entry.hasCard) {
            continue;
        }

        TerrainDrawItem item;
        const TerrainMaterialOutcome outcome =
            ChooseTerrainCardItem(table, materials, entry.row, item);
        if (outcome == TerrainMaterialOutcome::Skip) {
            continue;
        }

        RadiaTerrain terrain;
        terrain.row = entry.row;
        terrain.gpuRow = entry.gpuRow;
        terrain.localToWorld = entry.localToWorld;
        terrain.localBounds = table.Desc(entry.row).localBounds;
        terrain.bounds = entry.bounds;
        terrain.mirrored = table.NegativeDeterminant(entry.row);
        terrain.castShadow = table.Desc(entry.row).castShadow;
        terrain.contentStamp = table.Revision(entry.row);
        if (outcome == TerrainMaterialOutcome::Wait) {
            terrain.waiting = true;
        } else {
            const RenderMaterial* material = materials.Find(item.material);
            terrain.contentStamp =
                HashCombine(terrain.contentStamp, (uint64{item.material.slot.generation} << 32u) |
                                                      item.material.slot.index);
            terrain.contentStamp = HashCombine(
                terrain.contentStamp,
                material != nullptr ? table.MaterialRevision(*material, material->revision) : 0);
        }

        (void)out.TryPushBack(terrain);
    }

    return Result<void>::Success();
}

} // namespace rocks::render
