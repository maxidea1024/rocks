#include <Renderer/TerrainDraws.h>

#include <Core/Hash/TypeHash.h>
#include <RenderData/SceneChangeList.h>
#include <Renderer/InstanceBatches.h>
#include <Renderer/RenderMaterialTable.h>
#include <Renderer/RenderTerrainTable.h>
#include <Renderer/TerrainLod.h>
#include <Renderer/TerrainPolyteChoice.h>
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
                                      TerrainViewDrawMode mode, Array<TerrainDrawItem>& out,
                                      Array<TerrainDrawItem>& batched, bool editorView) noexcept {
    const bool surface = mode == TerrainViewDrawMode::Surface;
    const usize perRow = surface ? 2 : 1;
    if (auto reserved = out.TryEnsureCapacity(out.Size() + visibleRows.Size() * perRow);
        !reserved) {
        return Result<uint32>::Failure(reserved.Error());
    }

    // 투명은 굴절까지 둘, 물·Volume은 하나다. 보기 모드 view에는 섞는 항목이 없다.
    if (auto reserved =
            batched.TryEnsureCapacity(batched.Size() + (surface ? visibleRows.Size() * 2 : 0));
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
        // 보기 모드 view는 모드의 색만 보이므로 바탕을 바꾸지 않는다.
        TerrainMaterialPick pick;
        if (editorView && surface) {
            pick = table.EditorDisplays().ChooseBase(row, lod, materials);
        }

        if (pick.outcome != TerrainMaterialOutcome::Draw) {
            pick = table.ChooseMaterial(row, lod, materials);
        }

        if (pick.outcome == TerrainMaterialOutcome::Wait) {
            ++waiting;
            continue;
        }

        if (pick.outcome != TerrainMaterialOutcome::Draw) {
            continue;
        }

        const material::MaterialShaderTraitsFixed& traits = pick.material->traits;
        const graphics::CullMode cull = TerrainCull(table, row, *pick.material);
        // Volume 영역은 볼륨 안개 voxel화 항목 하나다(메시와 같다 — 보기 모드에도 없다).
        if (traits.domain == MaterialDomain::Volume) {
            if (surface) {
                (void)batched.TryPushBack(TerrainDrawItem{
                    row, lod, pick.id, MeshPass::VolumetricFogVoxelize, graphics::CullMode::None});
            }

            continue;
        }

        if (mode == TerrainViewDrawMode::Wireframe) {
            // 메시 WireframeItem과 같다: WPO 머티리얼은 머티리얼·cull, 나머지는 머티리얼 없음·cull
            // 없음(UE WireframeMaterial)이다.
            (void)out.TryPushBack(
                WireframeMaterialNeeded(traits)
                    ? TerrainDrawItem{row, lod, pick.id, MeshPass::Wireframe, cull}
                    : TerrainDrawItem{row, lod, {}, MeshPass::Wireframe, graphics::CullMode::None});
            continue;
        }

        if (mode == TerrainViewDrawMode::LightmapDensity) {
            // 메시와 같이 base pass에 그리는 것만이고 cull도 원래 머티리얼의
            // 것이다(Ignis 14.19.3절).
            if (!TranslucentPassNeeded(traits) && !SingleLayerWaterPassNeeded(traits)) {
                (void)out.TryPushBack(TerrainDrawItem{
                    row, lod, LightmapDensityMaterialNeeded(traits) ? pick.id : RenderMaterialId{},
                    MeshPass::LightmapDensity, cull});
            }

            continue;
        }

        // 투명은 투명 항목(굴절 머티리얼은 굴절 누적 항목도), 물은 물 항목이다 — depth·base가 없다.
        if (TranslucentPassNeeded(traits)) {
            (void)batched.TryPushBack(
                TerrainDrawItem{row, lod, pick.id, MeshPass::Translucent, cull});
            if (DistortionPassNeeded(traits)) {
                (void)batched.TryPushBack(
                    TerrainDrawItem{row, lod, pick.id, MeshPass::Distortion, cull});
            }

            continue;
        }

        if (SingleLayerWaterPassNeeded(traits)) {
            (void)batched.TryPushBack(
                TerrainDrawItem{row, lod, pick.id, MeshPass::SingleLayerWater, cull});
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

Result<uint32> AppendTerrainOverlayDraws(const RenderTerrainTable& table,
                                         const RenderMaterialTable& materials,
                                         Span<const uint32> visibleRows, Span<const float> lodBlock,
                                         bool wireframeFill,
                                         Array<TerrainDrawItem>& batched) noexcept {
    const RenderTerrainEditorDisplays& displays = table.EditorDisplays();
    if (displays.Count() == 0) {
        return Result<uint32>::Success(0);
    }

    uint32 skipped = 0;
    for (const uint32 row : visibleRows) {
        const uint32 overlayCount = displays.OverlayCount(row);
        const uint32 cell = table.LodCell(row);
        if (overlayCount == 0 || cell == NoTerrainLodCell || cell >= lodBlock.Size()) {
            continue;
        }

        const uint32 lod = TerrainDrawLod(table.Desc(row), lodBlock[cell]);
        for (uint32 index = 0; index < overlayCount; ++index) {
            const bool wireframe = displays.OverlayWireframe(row, index);
            if (wireframe && !wireframeFill) {
                ++skipped;
                continue;
            }

            const TerrainMaterialPick pick = displays.ChooseOverlay(row, index, materials);
            if (pick.outcome != TerrainMaterialOutcome::Draw) {
                continue;
            }

            TerrainDrawItem item;
            item.row = row;
            item.lod = lod;
            item.material = pick.id;
            item.pass = MeshPass::Translucent;
            item.cull = TerrainCull(table, row, *pick.material);
            item.wireframe = wireframe;
            if (auto pushed = batched.TryPushBack(item); !pushed) {
                return Result<uint32>::Failure(pushed.Error());
            }
        }
    }

    return Result<uint32>::Success(skipped);
}

bool FindTerrainTranslucentItem(const RenderTerrainTable& table,
                                const RenderMaterialTable& materials, uint32 row, float lodValue,
                                TerrainDrawItem& out) noexcept {
    const uint32 lod = TerrainDrawLod(table.Desc(row), lodValue);
    const TerrainMaterialPick pick = table.ChooseMaterial(row, lod, materials);
    if (pick.outcome != TerrainMaterialOutcome::Draw ||
        pick.material->traits.domain == MaterialDomain::Volume ||
        !TranslucentPassNeeded(pick.material->traits)) {
        return false;
    }

    out = TerrainDrawItem{row, lod, pick.id, MeshPass::Translucent,
                          TerrainCull(table, row, *pick.material)};
    return true;
}

TerrainMaterialOutcome ChooseTerrainCardItem(const RenderTerrainTable& table,
                                             const RenderMaterialTable& materials, uint32 row,
                                             TerrainDrawItem& out) noexcept {
    const TerrainMaterialPick pick = table.ChooseMaterial(row, 0, materials);
    if (pick.outcome != TerrainMaterialOutcome::Draw) {
        return pick.outcome;
    }

    const material::MaterialShaderTraitsFixed& traits = pick.material->traits;
    if (traits.domain == MaterialDomain::Volume || TranslucentPassNeeded(traits) ||
        SingleLayerWaterPassNeeded(traits)) {
        return TerrainMaterialOutcome::Skip;
    }

    out = TerrainDrawItem{row, 0, pick.id, MeshPass::RadiaCardCapture,
                          TerrainCull(table, row, *pick.material)};
    return TerrainMaterialOutcome::Draw;
}

uint32 CountWaitingTerrainDisplays(const RenderTerrainTable& table,
                                   const RenderMaterialTable& materials,
                                   Span<const uint32> visibleRows,
                                   Span<const float> lodBlock) noexcept {
    const RenderTerrainEditorDisplays& displays = table.EditorDisplays();
    if (displays.Count() == 0) {
        return 0;
    }

    uint32 waiting = 0;
    for (const uint32 row : visibleRows) {
        const uint32 cell = table.LodCell(row);
        if (cell == NoTerrainLodCell || cell >= lodBlock.Size()) {
            continue;
        }

        const uint32 lod = TerrainDrawLod(table.Desc(row), lodBlock[cell]);
        if (displays.ChooseBase(row, lod, materials).outcome == TerrainMaterialOutcome::Wait) {
            ++waiting;
        }

        const uint32 overlayCount = displays.OverlayCount(row);
        for (uint32 index = 0; index < overlayCount; ++index) {
            if (displays.ChooseOverlay(row, index, materials).outcome ==
                TerrainMaterialOutcome::Wait) {
                ++waiting;
            }
        }
    }

    return waiting;
}

Result<uint32> AppendTerrainVolumeBatches(const TerrainBatchSource& terrain, usize maxIndices,
                                          Array<uint32>& indices, Array<InstanceBatch>& batches,
                                          Array<uint32>& candidates) noexcept {
    uint32 skipped = 0;
    for (const TerrainDrawItem& item : terrain.items) {
        if (terrain.table == nullptr || item.pass != MeshPass::VolumetricFogVoxelize) {
            continue;
        }

        if (indices.Size() + 1 > maxIndices) {
            ++skipped;
            continue;
        }

        InstanceBatch batch;
        batch.pass = item.pass;
        batch.cull = item.cull;
        batch.material = item.material;
        batch.offset = static_cast<uint32>(indices.Size());
        batch.count = 1;
        batch.terrainRow = item.row;
        batch.terrainLod = item.lod;
        batch.terrainLodBlock = terrain.lodBlock;
        if (auto pushed = batches.TryPushBack(batch); !pushed) {
            return Result<uint32>::Failure(pushed.Error());
        }

        if (auto pushed = indices.TryPushBack(terrain.table->GpuRow(item.row)); !pushed) {
            return Result<uint32>::Failure(pushed.Error());
        }

        if (auto pushed = candidates.TryPushBack(InstanceCandidateUnculledGroup); !pushed) {
            return Result<uint32>::Failure(pushed.Error());
        }
    }

    return Result<uint32>::Success(skipped);
}

Result<void> AppendTerrainEditorBatches(const RenderTerrainTable& table,
                                        const RenderMaterialTable& materials,
                                        Span<const uint32> visibleRows, Span<const float> lodBlock,
                                        uint32 lodBlockIndex, TerrainEditorBatchKind kind,
                                        bool allowTranslucent, Array<InstanceBatch>& out) noexcept {
    const bool selection = kind == TerrainEditorBatchKind::Selection;
    for (const uint32 row : visibleRows) {
        const TerrainRenderDesc& desc = table.Desc(row);
        const uint32 cell = table.LodCell(row);
        const bool selected =
            (desc.editorFlags & (RenderInstanceEditorSelected | RenderInstanceEditorSubdued)) != 0;
        if (cell == NoTerrainLodCell || cell >= lodBlock.Size() || (selection && !selected)) {
            continue;
        }

        const uint32 lod = TerrainDrawLod(desc, lodBlock[cell]);
        const TerrainMaterialPick pick = table.ChooseMaterial(row, lod, materials);
        if (pick.outcome != TerrainMaterialOutcome::Draw) {
            continue;
        }

        const material::MaterialShaderTraitsFixed& traits = pick.material->traits;
        const bool translucent = TranslucentPassNeeded(traits);
        if (traits.domain == MaterialDomain::Volume ||
            (translucent && !selection && !allowTranslucent)) {
            continue;
        }

        InstanceBatch batch;
        batch.pass = selection     ? MeshPass::EditorSelection
                     : translucent ? MeshPass::HitProxyTranslucent
                                   : MeshPass::HitProxy;
        // UE EditorSelectionDepth는 컬하지 않는다(CM_None).
        batch.cull = selection ? graphics::CullMode::None : TerrainCull(table, row, *pick.material);
        batch.material = HitProxyMaterialNeeded(traits) ? pick.id : RenderMaterialId{};
        batch.count = 1;
        batch.terrainRow = row;
        batch.terrainLod = lod;
        batch.terrainLodBlock = lodBlockIndex;
        if (auto pushed = out.TryPushBack(batch); !pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
}

Result<void> AppendTerrainCustomDepthBatches(const RenderTerrainTable& table,
                                             const RenderMaterialTable& materials,
                                             Span<const uint32> visibleRows,
                                             Span<const float> lodBlock, uint32 lodBlockIndex,
                                             Array<InstanceBatch>& out) noexcept {
    for (const uint32 row : visibleRows) {
        const TerrainRenderDesc& desc = table.Desc(row);
        const uint32 cell = table.LodCell(row);
        if (!desc.renderCustomDepth || cell == NoTerrainLodCell || cell >= lodBlock.Size()) {
            continue;
        }

        const uint32 lod = TerrainDrawLod(desc, lodBlock[cell]);
        const TerrainMaterialPick pick = table.ChooseMaterial(row, lod, materials);
        if (pick.outcome != TerrainMaterialOutcome::Draw ||
            !CustomDepthPassNeeded(pick.material->traits)) {
            continue;
        }

        InstanceBatch batch;
        batch.pass = MeshPass::CustomDepth;
        batch.cull = TerrainCull(table, row, *pick.material);
        batch.material =
            CustomDepthMaterialNeeded(pick.material->traits) ? pick.id : RenderMaterialId{};
        batch.count = 1;
        batch.terrainRow = row;
        batch.terrainLod = lod;
        batch.terrainLodBlock = lodBlockIndex;
        batch.customStencilValue = desc.customDepthStencilValue;
        batch.customStencilMask = desc.customDepthStencilMask;
        if (auto pushed = out.TryPushBack(batch); !pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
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

bool TerrainRowCastsShadow(const RenderTerrainTable& table, uint32 row,
                           const TerrainPolyteChoice* polyte) noexcept {
    return table.IsRowAlive(row) && table.GpuRow(row) != NoTerrainGpuRow &&
           table.LodCell(row) != NoTerrainLodCell && table.Desc(row).castShadow &&
           (polyte == nullptr || !polyte->ReplacesTerrain(row));
}

bool ChooseTerrainShadowItem(const RenderTerrainTable& table, const RenderMaterialTable& materials,
                             uint32 row, float lodValue, TerrainDrawItem& out,
                             uint64* shadowRevision) noexcept {
    const TerrainRenderDesc& desc = table.Desc(row);
    const uint32 lod = TerrainDrawLod(desc, lodValue);
    const TerrainMaterialPick pick = table.ChooseMaterial(row, lod, materials);
    if (pick.outcome != TerrainMaterialOutcome::Draw) {
        return false;
    }

    // 투명·Volume은 이 그림자를 드리우지 않는다(메시와 같다 — 투명의 볼륨 그림자는
    // BuildTranslucentShadows). 물은 드리운다.
    const material::MaterialShaderTraitsFixed& traits = pick.material->traits;
    if (traits.domain == MaterialDomain::Volume || TranslucentPassNeeded(traits)) {
        return false;
    }

    const graphics::CullMode cull = desc.castShadowTwoSided
                                        ? graphics::CullMode::None
                                        : TerrainCull(table, row, *pick.material);
    out = ShadowDepthMaterialNeeded(traits)
              ? TerrainDrawItem{row, lod, pick.id, MeshPass::ShadowMaterial, cull}
              : TerrainDrawItem{row, lod, {}, MeshPass::ShadowDepth, cull};
    if (shadowRevision != nullptr) {
        // 고르기가 엔진 기본으로 바꿨으면 엔진 기본의 번호다(번호는 머티리얼 테이블 전체에서
        // 하나뿐이라 고른 머티리얼이 바뀌어도 서명이 달라진다).
        // 그림자를 머티리얼로 그리면 머티리얼이 읽는 컬렉션 값도 모양을 정한다.
        *shadowRevision =
            out.pass == MeshPass::ShadowMaterial
                ? table.MaterialRevision(*pick.material, pick.material->shadowRevision)
                : pick.material->shadowRevision;
    }

    return true;
}

uint64 TerrainShadowMaterialRevision(const RenderTerrainTable& table, const TerrainDrawItem& item,
                                     uint64 shadowRevision) noexcept {
    const uint64 values =
        item.pass == MeshPass::ShadowMaterial ? table.CustomPrimitiveDataHash(item.row) : 0;
    return values != 0 ? HashCombine(shadowRevision, values) : shadowRevision;
}

Result<void> AppendTerrainShadowDraws(const RenderTerrainTable& table,
                                      const RenderMaterialTable& materials,
                                      const ShadowViewSetup& setup, Span<const float> lodBlock,
                                      bool split, Array<TerrainDrawItem>& out,
                                      Array<ShadowStaticCaster>& staticCasters,
                                      const TerrainPolyteChoice* polyte) noexcept {
    for (uint32 row = 0; row < table.RowCount(); ++row) {
        if (!TerrainRowCastsShadow(table, row, polyte)) {
            continue;
        }

        const uint32 cell = table.LodCell(row);
        const TerrainRenderDesc& desc = table.Desc(row);
        TerrainDrawItem item;
        uint64 shadowRevision = 0;
        if (cell >= lodBlock.Size() ||
            !ShadowCasterOverlaps(setup, desc.bounds.origin, desc.bounds.sphereRadius) ||
            !ChooseTerrainShadowItem(table, materials, row, lodBlock[cell], item,
                                     &shadowRevision)) {
            continue;
        }

        if (auto pushed = out.TryPushBack(item); !pushed) {
            return pushed;
        }

        if (split) {
            const ShadowStaticCaster caster{
                TerrainShadowCasterRowBit | row,
                TerrainShadowShapeFrame(table.Revision(row), desc.heightmapRevision, item.lod),
                TerrainShadowMaterialRevision(table, item, shadowRevision)};
            if (auto pushed = staticCasters.TryPushBack(caster); !pushed) {
                return pushed;
            }
        }
    }

    return Result<void>::Success();
}

} // namespace rocks::render
