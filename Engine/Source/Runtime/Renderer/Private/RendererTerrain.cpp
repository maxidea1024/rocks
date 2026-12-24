#include <Core/Diagnostics/Log.h>
#include <Renderer/Renderer.h>
#include <Renderer/RendererLog.h>
#include <Renderer/SceneVisibility.h>
#include <Renderer/TerrainDraws.h>
#include <Renderer/TerrainLod.h>

// 렌더러의 지형 프레임 몫이다(Docs/Design/Renderer 45.2.9절 TNR1b3 — view 가시성·LOD 블록·그리기
// 항목, 그림자 caster, 프레임 자료).
namespace rocks::render {

Result<void> Renderer::AddViewTerrain(const RenderScene& scene, RenderViewResult& result) noexcept {
    result.visibleTerrain.Clear();
    result.terrainLods.Clear();
    result.terrainDraws.Clear();
    result.terrainWaiting = 0;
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

    if (auto visible = ComputeVisibleTerrain(table, result.view, *scheduler_, *allocator_,
                                             result.visibleTerrain);
        !visible) {
        return visible;
    }

    auto appended = AppendTerrainViewDraws(table, materials_, result.visibleTerrain.View(),
                                           result.terrainLods.View(), result.view.wireframe,
                                           result.terrainDraws);
    if (!appended) {
        return Result<void>::Failure(appended.Error());
    }

    result.terrainWaiting = appended.Value();
    return Result<void>::Success();
}

Result<void> Renderer::AddShadowTerrain(const RenderScene& scene, const ShadowViewSetup& setup,
                                        bool split, ShadowViewBatches& range) noexcept {
    range.terrainOffset = static_cast<uint32>(shadows_.terrainDraws.Size());
    range.terrainCount = 0;
    // VoxelSun은 VoxelConeTracing 몫이다(TNR1d).
    // 물체별 그림자에는 그 물체만 있다(53.3절). 지형은 아직 굽지 않은 정적 물체다(30.6.6절 RS7e2c).
    if (!terrainSettings_.allowShadows || setup.kind == ShadowViewKind::VoxelSun ||
        setup.kind == ShadowViewKind::Object || setup.casters == ShadowCasterSet::Baked ||
        setup.unbuiltCasters != UnbuiltCasterRule::Draw || viewCount_ == 0) {
        return Result<void>::Success();
    }

    // LOD 블록은 그 그림자 view의 주 view 것이다(cascade는 그 view, local은 묶음의 첫 view — UE
    // FindViewForShadow가 처음 관련 view를 고른다).
    const uint32 lodView = setup.contextView;
    if (lodView >= viewCount_) {
        return Result<void>::Success();
    }

    range.terrainLodView = lodView;
    if (auto appended = AppendTerrainShadowDraws(scene.Terrains(), materials_, setup,
                                                 views_[lodView].terrainLods.View(), split,
                                                 shadows_.terrainDraws, shadows_.staticCasters);
        !appended) {
        return appended;
    }

    range.terrainCount = static_cast<uint32>(shadows_.terrainDraws.Size()) - range.terrainOffset;
    return Result<void>::Success();
}

Result<void> Renderer::BuildTerrain(const RenderScene& scene) noexcept {
    const RenderTerrainTable& table = scene.Terrains();
    if (table.LiveCount() == 0) {
        terrain_.Clear();
        terrainOverLimitLogged_ = false;
        return Result<void>::Success();
    }

    Array<Span<const float>> blocks(*allocator_);
    if (auto reserved = blocks.TryReserve(viewCount_); !reserved) {
        terrain_.Clear();
        return reserved;
    }

    for (usize view = 0; view < viewCount_; ++view) {
        (void)blocks.TryPushBack(views_[view].terrainLods.View());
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
