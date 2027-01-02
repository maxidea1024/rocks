#include <Renderer/TerrainVoxelTracker.h>

#include <Core/Hash/TypeHash.h>
#include <Core/Math/MathUtility.h>
#include <Renderer/InstanceBatches.h>
#include <Renderer/RenderMaterialTable.h>
#include <Renderer/RenderTerrainTable.h>
#include <Renderer/TerrainLod.h>
#include <Renderer/TerrainVoxels.h>

// view 하나의 지형 voxel 점유·바뀜 추적이다(Docs/Design/Renderer 45.2.12절 TNR1d3b).
namespace rocks::render {

namespace {

// voxel로 만드는 표면인가(불투명·마스크 — 투명·물·Volume은 메시도 voxel에 넣지 않는다)다.
bool IsVoxelizedTerrainMaterial(const material::MaterialShaderTraitsFixed& traits) noexcept {
    return traits.domain != MaterialDomain::Volume && !TranslucentPassNeeded(traits) &&
           !SingleLayerWaterPassNeeded(traits);
}

// 단계와 무관한 값이 같은가다.
bool SameTerrainVoxelSurface(const TerrainVoxelRow& a, const TerrainVoxelRow& b) noexcept {
    return a.bounds.min == b.bounds.min && a.bounds.max == b.bounds.max &&
           a.localToWorld == b.localToWorld && a.sectionBase == b.sectionBase &&
           a.componentSizeQuads == b.componentSizeQuads &&
           a.subsectionSizeQuads == b.subsectionSizeQuads && a.numSubsections == b.numSubsections &&
           a.heightmap == b.heightmap && a.heightmapScaleBias == b.heightmapScaleBias &&
           a.heightmapRevision == b.heightmapRevision && a.holeRevision == b.holeRevision &&
           a.lodBias == b.lodBias && a.weightmapScaleBias == b.weightmapScaleBias &&
           a.weightmapSubsectionOffset == b.weightmapSubsectionOffset;
}

// 두 값 사이에서 다시 만들 단계다(어느 쪽에도 없는 단계는 빠진다).
void CompareTerrainVoxelRows(const TerrainVoxelRow& before, const TerrainVoxelRow& after,
                             uint32 levelCount, uint32& dirty, uint32& stale) noexcept {
    dirty = 0;
    stale = 0;
    const uint32 either = before.levels | after.levels;
    if (either == 0) {
        return;
    }

    if (before.levels == 0 || after.levels == 0 || !SameTerrainVoxelSurface(before, after)) {
        dirty = either;
        return;
    }

    dirty = before.levels ^ after.levels;
    for (uint32 level = 0; level < levelCount; ++level) {
        const uint32 bit = 1u << level;
        if ((before.levels & after.levels & bit) == 0) {
            continue;
        }

        if (before.lods[level] != after.lods[level] ||
            !(before.materials[level] == after.materials[level]) ||
            before.materialStructures[level] != after.materialStructures[level]) {
            dirty |= bit;
        } else if (before.materialValues[level] != after.materialValues[level]) {
            stale |= bit;
        }
    }
}

} // namespace

TerrainVoxelTracker::TerrainVoxelTracker(Allocator& allocator) noexcept
    : rows_(allocator), changes_(allocator), pages_(allocator), boundsScratch_(allocator) {
}

void TerrainVoxelTracker::Clear() noexcept {
    rows_.Clear();
    changes_.Clear();
    pages_.Clear();
    validLevels_ = 0;
}

Result<void> TerrainVoxelTracker::Update(const RenderTerrainTable& table,
                                         const RenderMaterialTable& materials,
                                         const VoxelConeTracingSettings& settings,
                                         Span<const float> lodBlocks, Span<const uint8> readyRows,
                                         const Vec3d& camera) noexcept {
    const usize levelPages =
        static_cast<usize>(settings.pagesPerAxis) * settings.pagesPerAxis * settings.pagesPerAxis;
    if (pages_.Size() != levelPages * settings.levels) {
        validLevels_ = 0;
        if (auto sized = pages_.TryResize(levelPages * settings.levels); !sized) {
            Clear();
            return sized;
        }
    }

    uint32 occupancyLevels = 0;
    if (auto updated =
            UpdateRows(table, materials, settings, lodBlocks, readyRows, occupancyLevels);
        !updated) {
        Clear();
        return updated;
    }

    // 창이 움직였거나 들어 있는 행이 바뀐 단계만 점유를 다시 만든다.
    for (uint32 level = 0; level < settings.levels; ++level) {
        const uint32 bit = 1u << level;
        const IntVec3 window = VoxelWindowOriginAt(settings, level, camera);
        if ((validLevels_ & bit) != 0 && (occupancyLevels & bit) == 0 &&
            windows_[level] == window) {
            continue;
        }

        windows_[level] = window;
        if (auto rebuilt = RebuildPages(table, settings, level); !rebuilt) {
            Clear();
            return rebuilt;
        }

        validLevels_ |= bit;
    }

    return Result<void>::Success();
}

Result<void> TerrainVoxelTracker::UpdateRows(const RenderTerrainTable& table,
                                             const RenderMaterialTable& materials,
                                             const VoxelConeTracingSettings& settings,
                                             Span<const float> lodBlocks,
                                             Span<const uint8> readyRows,
                                             uint32& occupancyLevels) noexcept {
    changes_.Clear();
    const uint32 rowCount = table.RowCount();
    const usize cells = table.LodCellCount();
    const bool hasLods = cells != 0 && lodBlocks.Size() == cells * settings.levels;
    const usize tracked = math::Max(static_cast<usize>(rowCount), rows_.Size());
    if (auto sized = rows_.TryResize(tracked); !sized) {
        return sized;
    }

    for (usize index = 0; index < tracked; ++index) {
        const uint32 row = static_cast<uint32>(index);
        TerrainVoxelRow current;
        if (hasLods && index < readyRows.Size() && readyRows[index] != 0 && row < rowCount &&
            table.IsRowAlive(row) && table.LodCell(row) != NoTerrainLodCell &&
            table.Desc(row).visibleInMainPass) {
            const TerrainRenderDesc& desc = table.Desc(row);
            for (uint32 level = 0; level < settings.levels; ++level) {
                const uint32 lod =
                    TerrainDrawLod(desc, lodBlocks[level * cells + table.LodCell(row)]);
                const TerrainMaterialPick pick = table.ChooseMaterial(row, lod, materials);
                if (pick.outcome != TerrainMaterialOutcome::Draw ||
                    !IsVoxelizedTerrainMaterial(pick.material->traits)) {
                    continue;
                }

                current.levels |= 1u << level;
                current.lods[level] = static_cast<uint8>(lod);
                current.materials[level] = pick.id;
                current.materialStructures[level] = pick.material->structureRevision;
                current.materialValues[level] =
                    HashCombine(table.MaterialRevision(*pick.material, pick.material->revision),
                                table.CustomPrimitiveDataHash(row));
            }

            current.bounds = VoxelBounds{desc.bounds.origin - desc.bounds.boxExtent,
                                         desc.bounds.origin + desc.bounds.boxExtent};
            current.localToWorld = desc.localToWorld;
            current.sectionBase = desc.sectionBase;
            current.componentSizeQuads = desc.componentSizeQuads;
            current.subsectionSizeQuads = desc.subsectionSizeQuads;
            current.numSubsections = desc.numSubsections;
            current.heightmap = desc.heightmap;
            current.heightmapScaleBias = desc.heightmapScaleBias;
            current.heightmapRevision = desc.heightmapRevision;
            current.holeRevision = desc.holeRevision;
            current.lodBias = desc.lodBias;
            current.weightmapScaleBias = desc.weightmapScaleBias;
            current.weightmapSubsectionOffset = desc.weightmapSubsectionOffset;
        }

        TerrainVoxelRow& before = rows_[index];
        uint32 dirty = 0;
        uint32 stale = 0;
        CompareTerrainVoxelRows(before, current, settings.levels, dirty, stale);
        occupancyLevels |= dirty;
        if (const uint32 left = dirty & before.levels; left != 0) {
            if (auto pushed = changes_.TryPushBack(TerrainVoxelChange{left, 0, before.bounds});
                !pushed) {
                return pushed;
            }
        }

        const uint32 entered = dirty & current.levels;
        if ((entered | stale) != 0) {
            if (auto pushed =
                    changes_.TryPushBack(TerrainVoxelChange{entered, stale, current.bounds});
                !pushed) {
                return pushed;
            }
        }

        before = current;
    }

    return rows_.TryResize(rowCount);
}

Result<void> TerrainVoxelTracker::RebuildPages(const RenderTerrainTable& table,
                                               const VoxelConeTracingSettings& settings,
                                               uint32 level) noexcept {
    const usize levelPages = pages_.Size() / settings.levels;
    const Span<uint8> pages = pages_.View().Slice(level * levelPages, levelPages);
    for (uint8& page : pages) {
        page = 0;
    }

    const double pageSize = VoxelPageSizeOfLevel(settings, level);
    const IntVec3& window = windows_[level];
    const double side = static_cast<double>(settings.pagesPerAxis);
    const Vec3d windowMin(window.x * pageSize, window.y * pageSize, window.z * pageSize);
    const Vec3d windowMax = windowMin + Vec3d(side, side, side) * pageSize;
    for (usize row = 0; row < rows_.Size(); ++row) {
        const TerrainVoxelRow& entry = rows_[row];
        if ((entry.levels & (1u << level)) == 0 || entry.bounds.min.x > windowMax.x ||
            entry.bounds.max.x < windowMin.x || entry.bounds.min.y > windowMax.y ||
            entry.bounds.max.y < windowMin.y || entry.bounds.min.z > windowMax.z ||
            entry.bounds.max.z < windowMin.z) {
            continue;
        }

        boundsScratch_.Clear();
        if (auto appended = AppendTerrainVoxelBounds(table.Desc(static_cast<uint32>(row)),
                                                     entry.lods[level], boundsScratch_);
            !appended) {
            return appended;
        }

        MarkTerrainVoxelPages(settings, level, window, boundsScratch_.View(), pages);
    }

    return Result<void>::Success();
}

} // namespace rocks::render
