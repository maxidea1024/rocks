#include <Core/Diagnostics/Log.h>
#include <Renderer/IndirectLighting.h>
#include <Renderer/RadiaScene.h>
#include <Renderer/Renderer.h>
#include <Renderer/RendererLog.h>
#include <Renderer/SceneVisibility.h>
#include <Renderer/TerrainDraws.h>
#include <Renderer/TerrainLod.h>
#include <Renderer/TerrainVoxels.h>
#include <Renderer/VoxelConeTracing.h>
#include <TraceCapture/TraceCpuScope.h>

// 렌더러의 지형 프레임 몫이다(Docs/Design/Renderer 45.2.9절 TNR1b3 — view 가시성·LOD 블록·그리기
// 항목, 그림자 caster, 프레임 자료 — 45.2.12절 TNR1d3b voxel LOD 블록).
namespace rocks::render {

void Renderer::ClearViewTerrain(RenderViewResult& result) noexcept {
    result.visibleTerrain.Clear();
    result.editorTerrain.Clear();
    result.terrainLods.Clear();
    result.terrainDraws.Clear();
    result.terrainBatchDraws.Clear();
    result.terrainCullRows.Clear();
    result.terrainWaiting = 0;
    result.terrainPolyteRows = 0;
    result.terrainDisplaysWaiting = 0;
}

Result<void> Renderer::AddViewTerrain(const RenderScene& scene, RenderViewResult& result,
                                      bool editorView, bool usesPolyte) noexcept {
    ClearViewTerrain(result);
    const RenderTerrainTable& table = scene.Terrains();
    if (table.LiveCount() == 0) {
        return Result<void>::Success();
    }

    // LOD 블록은 그리는 행이 없어도 만든다(그림자 caster가 이 블록을 읽는다).
    if (auto sized = result.terrainLods.TryResize(table.LodCellCount()); !sized) {
        return sized;
    }

    TerrainLodOverrides overrides;
    overrides.system = terrainSettings_.forcedLod;
    overrides.view = result.view.forcedLod;
    const Vec3d& origin = result.view.cameraLocation;
    const Mat4d& viewToClip = result.view.viewToClipNoJitter;
    if (terrainSettings_.asyncLodComputation && table.RowCount() >= TerrainLodMinBatchRows) {
        if (auto filled =
                FillTerrainLodBlockParallel(table, origin, viewToClip, overrides, *scheduler_,
                                            *allocator_, result.terrainLods.View());
            !filled) {
            return filled;
        }
    } else {
        FillTerrainLodBlock(table, origin, viewToClip, overrides, result.terrainLods.View());
    }

    if (auto visible =
            ComputeVisibleTerrain(table, scene.TerrainVirtualTextures().Rows(), result.view,
                                  *scheduler_, *allocator_, result.visibleTerrain);
        !visible) {
        return visible;
    }

    if (editorView) {
        if (auto copied = result.editorTerrain.TryAppend(result.visibleTerrain.View()); !copied) {
            return copied;
        }
    }

    const usize visibleRows = result.visibleTerrain.Size();
    terrainPolyte_.FilterTerrain(usesPolyte, result.visibleTerrain);
    result.terrainPolyteRows = static_cast<uint32>(visibleRows - result.visibleTerrain.Size());
    const TerrainViewDrawMode mode = result.view.wireframe ? TerrainViewDrawMode::Wireframe
                                     : result.view.lightmapDensity
                                         ? TerrainViewDrawMode::LightmapDensity
                                         : TerrainViewDrawMode::Surface;
    auto appended = AppendTerrainViewDraws(table, materials_, result.visibleTerrain.View(),
                                           result.terrainLods.View(), mode, result.terrainDraws,
                                           result.terrainBatchDraws, editorView);
    if (!appended) {
        return Result<void>::Failure(appended.Error());
    }

    result.terrainWaiting = appended.Value();
    // Lightmap Density view에는 편집 덧그리기가 없다(색을 가린다 — Ignis 14.19.3절).
    if (!editorView || mode == TerrainViewDrawMode::LightmapDensity) {
        return Result<void>::Success();
    }

    result.terrainDisplaysWaiting = CountWaitingTerrainDisplays(
        table, materials_, result.visibleTerrain.View(), result.terrainLods.View());
    auto skipped = AppendTerrainOverlayDraws(table, materials_, result.visibleTerrain.View(),
                                             result.terrainLods.View(), wireframeFill_,
                                             result.terrainBatchDraws);
    if (!skipped) {
        return Result<void>::Failure(skipped.Error());
    }

    if (skipped.Value() != 0 && !terrainWireframeOverlayReported_) {
        terrainWireframeOverlayReported_ = true;
        Log::Warning(LogRenderer, "Terrain editor wireframe overlays need "
                                  "DeviceFeatures::wireframeFill; they are not drawn");
    }

    return Result<void>::Success();
}

Result<void> Renderer::BuildTerrainVoxelLods(const RenderScene& scene) noexcept {
    terrainVoxelLods_.Clear();
    const RenderTerrainTable& table = scene.Terrains();
    bool requested = false;
    for (usize view = 0; view < viewCount_; ++view) {
        requested =
            requested || views_[view].view.indirectLighting.gi == DynamicGiMethod::VoxelConeTracing;
    }

    // 설정 오류는 voxel pass가 알린다(RendererGpu::AddVoxelConeTracingPasses).
    if (!requested || table.LiveCount() == 0 ||
        ValidateVoxelConeTracingSettings(voxelConeTracing_) != nullptr) {
        terrainVoxelOverLimitLogged_ = false;
        return Result<void>::Success();
    }

    // voxel 블록 때문에만 상한을 넘으면 voxel만 뺀다(화면 지형은 그대로 그린다). view 블록만으로도
    // 넘으면 지형 전체를 그리지 않고 BuildTerrain이 알린다.
    if (TerrainFrameElementCount(table, viewCount_ + voxelConeTracing_.levels) >
        maxTerrainDataElements_) {
        if (!terrainVoxelOverLimitLogged_ &&
            TerrainFrameElementCount(table, viewCount_) <= maxTerrainDataElements_) {
            terrainVoxelOverLimitLogged_ = true;
            Log::Error(LogRenderer,
                       "Terrain data with voxel LOD blocks exceeds the device typed buffer limit "
                       "of {Limit} elements; terrain is left out of voxel cone tracing",
                       maxTerrainDataElements_);
        }

        return Result<void>::Success();
    }

    terrainVoxelOverLimitLogged_ = false;
    return FillTerrainVoxelLods(table, voxelConeTracing_, *allocator_, terrainVoxelLods_);
}

Result<void> Renderer::AddShadowTerrain(const RenderScene& scene, const ShadowViewSetup& setup,
                                        bool split, bool usesPolyte,
                                        ShadowViewBatches& range) noexcept {
    range.terrainOffset = static_cast<uint32>(shadows_.terrainDraws.Size());
    range.terrainCount = 0;
    // 물체별 그림자에는 그 물체만 있다(53.3절). 지형은 아직 굽지 않은 정적 물체다(30.6.6절 RS7e2c).
    if (!terrainSettings_.allowShadows || setup.kind == ShadowViewKind::Object ||
        setup.casters == ShadowCasterSet::Baked ||
        setup.unbuiltCasters != UnbuiltCasterRule::Draw || viewCount_ == 0) {
        return Result<void>::Success();
    }

    Span<const float> lodBlock;
    if (setup.kind == ShadowViewKind::VoxelSun) {
        // voxel 태양 그림자는 voxel과 같은 표면이 드리운다(45.2.12절 TNR1d3c — 그 단계의 voxel LOD
        // 블록). 블록이 없으면(상한 초과) voxel에도 지형이 없다.
        const usize cells = scene.Terrains().LodCellCount();
        if ((setup.index + 1) * cells > terrainVoxelLods_.Size()) {
            return Result<void>::Success();
        }

        lodBlock = terrainVoxelLods_.View().Slice(setup.index * cells, cells);
        range.terrainLodBlock = TerrainVoxelLodBlock(setup.index);
    } else {
        // LOD 블록은 그 그림자 view의 주 view 것이다(cascade는 그 view, local은 묶음의 첫 view — UE
        // FindViewForShadow가 처음 관련 view를 고른다).
        const uint32 lodView = setup.contextView;
        if (lodView >= viewCount_) {
            return Result<void>::Success();
        }

        lodBlock = views_[lodView].terrainLods.View();
        range.terrainLodBlock = lodView;
    }

    if (auto appended = AppendTerrainShadowDraws(
            scene.Terrains(), materials_, setup, lodBlock, split, shadows_.terrainDraws,
            shadows_.staticCasters, usesPolyte ? &terrainPolyte_ : nullptr);
        !appended) {
        return appended;
    }

    range.terrainCount = static_cast<uint32>(shadows_.terrainDraws.Size()) - range.terrainOffset;
    return Result<void>::Success();
}

Result<void> Renderer::AddTerrainCardLods(const RenderScene& scene,
                                          Array<Span<const float>>& blocks) noexcept {
    const RenderTerrainTable& table = scene.Terrains();
    const RadiaScene* radia = radia_.FindScene(scene.Id());
    if (radia == nullptr || !radia->CapturesTerrain() || table.LodCellCount() == 0) {
        return Result<void>::Success();
    }

    // 이 블록 때문에만 상한을 넘으면 카드만 뒤로 미룬다. 앞 블록만으로도 넘으면 BuildTerrain이
    // 알린다.
    if (TerrainFrameElementCount(table, blocks.Size() + 1) > maxTerrainDataElements_) {
        if (!terrainCardOverLimitLogged_ &&
            TerrainFrameElementCount(table, blocks.Size()) <= maxTerrainDataElements_) {
            terrainCardOverLimitLogged_ = true;
            Log::Error(LogRenderer,
                       "Terrain data with the Radia card LOD block exceeds the device typed buffer "
                       "limit of {Limit} elements; the surface cache has no terrain",
                       maxTerrainDataElements_);
        }

        return Result<void>::Success();
    }

    terrainCardOverLimitLogged_ = false;
    if (auto sized = terrainCardLods_.TryResize(table.LodCellCount()); !sized) {
        return sized;
    }

    for (float& lod : terrainCardLods_) {
        lod = 0.0f;
    }

    terrainCardLodBlock_ = static_cast<uint32>(blocks.Size());
    return blocks.TryPushBack(terrainCardLods_.View());
}

Result<void> Renderer::BuildTerrain(const RenderScene& scene) noexcept {
    ROCKS_TRACE_CPU_SCOPE("Renderer.BuildTerrain");
    terrainCardLodBlock_ = NoRadiaTerrainLodBlock;
    const RenderTerrainTable& table = scene.Terrains();
    if (table.LiveCount() == 0) {
        terrain_.Clear();
        terrainOverLimitLogged_ = false;
        return Result<void>::Success();
    }

    Array<Span<const float>> blocks(*allocator_);
    const usize cells = table.LodCellCount();
    const usize voxelBlocks = cells == 0 ? 0 : terrainVoxelLods_.Size() / cells;
    if (auto reserved = blocks.TryReserve(viewCount_ + voxelBlocks); !reserved) {
        terrain_.Clear();
        return reserved;
    }

    for (usize view = 0; view < viewCount_; ++view) {
        (void)blocks.TryPushBack(views_[view].terrainLods.View());
    }

    for (usize level = 0; level < voxelBlocks; ++level) {
        (void)blocks.TryPushBack(terrainVoxelLods_.View().Slice(level * cells, cells));
    }

    if (auto added = AddTerrainCardLods(scene, blocks); !added) {
        terrain_.Clear();
        return added;
    }

    if (auto built = BuildTerrainFrame(table, blocks.View(), maxTerrainDataElements_, terrain_);
        !built) {
        return built;
    }

    if (terrain_.overLimit) {
        if (!terrainOverLimitLogged_) {
            terrainOverLimitLogged_ = true;
            Log::Error(LogRenderer,
                       "Terrain data exceeds the device typed buffer limit of {Limit} elements; "
                       "terrain is not drawn this frame",
                       maxTerrainDataElements_);
        }
    } else {
        terrainOverLimitLogged_ = false;
    }

    return Result<void>::Success();
}

} // namespace rocks::render
