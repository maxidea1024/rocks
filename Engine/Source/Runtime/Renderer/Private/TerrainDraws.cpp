#include <Renderer/TerrainDraws.h>

#include <Core/Math/MathUtility.h>
#include <Renderer/InstanceBatches.h>
#include <Renderer/RenderMaterialTable.h>
#include <Renderer/RenderTerrainTable.h>
#include <Renderer/TerrainLod.h>
#include <RendererShaders/RendererShaderTypes.h>

namespace rocks::render {

namespace {

// 그림자 캐시 shapeFrame 칸 배치다(shapeFrame = revision << 40 | heightmap revision << 8 | LOD).
constexpr uint32 TerrainShapeRevisionShift = 40;
constexpr uint32 TerrainShapeHeightmapShift = 8;
constexpr uint64 TerrainShapeLodMask = 0xFFu;

// 고른 머티리얼의 cull이다(양면 None, 행렬식 음수 Front, 아니면 Back — 메시와 같다).
graphics::CullMode TerrainCull(const RenderTerrainTable& table, uint32 row,
                               const RenderMaterial& material) noexcept {
    if (material.state.twoSided) {
        return graphics::CullMode::None;
    }

    return table.NegativeDeterminant(row) ? graphics::CullMode::Front : graphics::CullMode::Back;
}

} // namespace

// revision은 위 24 bit에만 들어간다(넘는 bit는 잘린다 — 2^24번 값 교체 뒤 같은 서명이 날 수 있으나
// 같은 행·같은 LOD·같은 heightmap revision까지 겹쳐야 해 실질 충돌은 없다).
uint64 TerrainShadowShapeFrame(uint64 revision, uint32 heightmapRevision, uint32 lod) noexcept {
    return (revision << TerrainShapeRevisionShift) |
           (static_cast<uint64>(heightmapRevision) << TerrainShapeHeightmapShift) |
           (static_cast<uint64>(lod) & TerrainShapeLodMask);
}

Result<uint32> AppendTerrainViewDraws(const RenderTerrainTable& table,
                                      const RenderMaterialTable& materials,
                                      Span<const uint32> visibleRows, Span<const float> lodBlock,
                                      bool wireframe, Array<TerrainDrawItem>& out) noexcept {
    const usize perRow = wireframe ? 1 : 2;
    if (auto reserved = out.TryEnsureCapacity(out.Size() + visibleRows.Size() * perRow);
        !reserved) {
        return Result<uint32>::Failure(reserved.Error());
    }

    uint32 waiting = 0;
    for (const uint32 row : visibleRows) {
        const uint32 cell = table.LodCell(row);
        if (cell == NoTerrainLodCell || cell >= lodBlock.Size()) {
            continue;
        }

        const uint32 lod = TerrainDrawLod(table.Desc(row), lodBlock[cell]);
        const TerrainMaterialPick pick = table.ChooseMaterial(row, lod, materials);
        if (pick.outcome == TerrainMaterialOutcome::Wait) {
            ++waiting;
            continue;
        }

        if (pick.outcome != TerrainMaterialOutcome::Draw) {
            continue;
        }

        const material::MaterialShaderTraitsFixed& traits = pick.material->traits;
        const graphics::CullMode cull = TerrainCull(table, row, *pick.material);
        if (wireframe) {
            // 메시 WireframeItem과 같다: WPO 머티리얼은 머티리얼·cull, 나머지는 머티리얼 없음·cull
            // 없음(UE WireframeMaterial)이다.
            (void)out.TryPushBack(
                WireframeMaterialNeeded(traits)
                    ? TerrainDrawItem{row, lod, pick.id, MeshPass::Wireframe, cull}
                    : TerrainDrawItem{row, lod, {}, MeshPass::Wireframe, graphics::CullMode::None});
            continue;
        }

        (void)out.TryPushBack(
            DepthPassVertexNeeded(traits)
                ? TerrainDrawItem{row, lod, pick.id, MeshPass::MaterialDepth, cull}
                : TerrainDrawItem{row, lod, {}, MeshPass::PositionDepth, cull});
        (void)out.TryPushBack(TerrainDrawItem{row, lod, pick.id, MeshPass::BasePass, cull});
    }

    return Result<uint32>::Success(waiting);
}

Result<uint32> AppendTerrainCullEntries(const RenderTerrainTable& table,
                                        const RenderMaterialTable& materials,
                                        Span<const uint32> visibleTerrain, uint32 firstCandidate,
                                        uint32 maxIndices, Array<TerrainDrawItem>& draws,
                                        Array<uint32>& indices, Array<uint32>& candidates,
                                        Array<uint32>& cullRows) noexcept {
    cullRows.Clear();
    if (auto reserved = cullRows.TryReserve(visibleTerrain.Size()); !reserved) {
        return Result<uint32>::Failure(reserved.Error());
    }

    if (auto reserved = indices.TryEnsureCapacity(indices.Size() + draws.Size()); !reserved) {
        return Result<uint32>::Failure(reserved.Error());
    }

    if (auto reserved = candidates.TryEnsureCapacity(candidates.Size() + draws.Size()); !reserved) {
        return Result<uint32>::Failure(reserved.Error());
    }

    // 항목은 visibleTerrain 순서이고 한 행의 항목은 이어져 있다(머티리얼을 기다리는 행은 항목이
    // 없다).
    uint32 skipped = 0;
    usize read = 0;
    usize kept = 0;
    for (usize position = 0; position < visibleTerrain.Size(); ++position) {
        const uint32 row = visibleTerrain[position];
        const uint32 gpuRow = table.GpuRow(row);
        usize end = read;
        bool movesVertices = false;
        while (end < draws.Size() && draws[end].row == row) {
            // 위치 전용 depth 항목에는 머티리얼이 없으므로 base 항목의 머티리얼로 본다.
            const RenderMaterial* material =
                draws[end].material.IsNull() ? nullptr : materials.Find(draws[end].material);
            movesVertices = movesVertices || (material != nullptr && material->traits.usesWpo);
            ++end;
        }

        // 정점을 옮기는 머티리얼은 bounds 밖으로 나갈 수 있어 판정에서 뺀다(27.3절).
        (void)cullRows.TryPushBack(gpuRow | (movesVertices ? InstanceCullAlwaysVisibleBit : 0u));
        const usize count = end - read;
        if (indices.Size() + count > maxIndices) {
            skipped += static_cast<uint32>(count);
            read = end;
            continue;
        }

        const uint32 candidate = firstCandidate + static_cast<uint32>(position);
        for (; read < end; ++read) {
            TerrainDrawItem item = draws[read];
            item.listEntry = static_cast<uint32>(indices.Size());
            const uint32 group = item.pass == MeshPass::BasePass ? InstanceCandidateFinalGroup
                                                                 : InstanceCandidateDepthGroup;
            (void)indices.TryPushBack(gpuRow);
            (void)candidates.TryPushBack((candidate & InstanceCandidateIndexMask) | group);
            draws[kept++] = item;
        }
    }

    if (auto trimmed = draws.TryResize(kept); !trimmed) {
        return Result<uint32>::Failure(trimmed.Error());
    }

    return Result<uint32>::Success(skipped);
}

Result<void> AppendTerrainShadowDraws(const RenderTerrainTable& table,
                                      const RenderMaterialTable& materials,
                                      const ShadowViewSetup& setup, Span<const float> lodBlock,
                                      bool split, Array<TerrainDrawItem>& out,
                                      Array<ShadowStaticCaster>& staticCasters) noexcept {
    for (uint32 row = 0; row < table.RowCount(); ++row) {
        if (!table.IsRowAlive(row) || table.GpuRow(row) == NoTerrainGpuRow) {
            continue;
        }

        const uint32 cell = table.LodCell(row);
        const TerrainRenderDesc& desc = table.Desc(row);
        if (cell == NoTerrainLodCell || cell >= lodBlock.Size() || !desc.castShadow ||
            !ShadowCasterOverlaps(setup, desc.bounds.origin, desc.bounds.sphereRadius)) {
            continue;
        }

        const uint32 lod = TerrainDrawLod(desc, lodBlock[cell]);
        const TerrainMaterialPick pick = table.ChooseMaterial(row, lod, materials);
        if (pick.outcome != TerrainMaterialOutcome::Draw) {
            continue;
        }

        const graphics::CullMode cull = TerrainCull(table, row, *pick.material);
        const TerrainDrawItem item =
            ShadowDepthMaterialNeeded(pick.material->traits)
                ? TerrainDrawItem{row, lod, pick.id, MeshPass::ShadowMaterial, cull}
                : TerrainDrawItem{row, lod, {}, MeshPass::ShadowDepth, cull};
        if (auto pushed = out.TryPushBack(item); !pushed) {
            return pushed;
        }

        if (split) {
            // 머티리얼 셰이더로 그리는데 Terrain 셰이더가 없으면 GPU 쪽이 엔진 기본으로 바꿔
            // 그린다(TerrainPassesOf). 여기서는 알 수 없으므로 둘 중 늦은 번호를 쓴다(번호는 표
            // 전체에서 커지기만 하므로 어느 쪽이 바뀌어도 달라진다).
            uint64 materialRevision = pick.material->shadowRevision;
            const RenderMaterial* engineDefault = materials.FindEngineDefault();
            if (item.pass == MeshPass::ShadowMaterial && engineDefault != nullptr) {
                materialRevision = math::Max(materialRevision, engineDefault->shadowRevision);
            }

            const ShadowStaticCaster caster{
                TerrainShadowCasterRowBit | row,
                TerrainShadowShapeFrame(table.Revision(row), desc.heightmapRevision, lod),
                materialRevision};
            if (auto pushed = staticCasters.TryPushBack(caster); !pushed) {
                return pushed;
            }
        }
    }

    return Result<void>::Success();
}

} // namespace rocks::render
