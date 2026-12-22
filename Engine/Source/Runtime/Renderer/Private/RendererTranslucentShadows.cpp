#include <Core/Diagnostics/Log.h>
#include <RenderData/SceneChangeList.h>
#include <Renderer/RenderMaterialTable.h>
#include <Renderer/RenderTerrainTable.h>
#include <Renderer/Renderer.h>
#include <Renderer/RendererLog.h>
#include <Renderer/TerrainLod.h>
#include <RendererShaders/RendererShaderTypes.h>

// 물체별 반투명 그림자 프레임이다(Docs/Design/Renderer 52.12절 TLV6c1 — UE
// CreatePerObjectProjectedShadow의 반투명 갈래): 그림자 광원 ∧ castTranslucentShadows와 보이는
// 반투명 인스턴스 ∧ RenderInstanceCastVolumetricTranslucentShadow 쌍마다 구 맞춤 투영·해상도·atlas
// 배치. 투명 지형도 같은 규칙이다(45.2.12절 TNR1d2 — TerrainRenderDesc::
// castVolumetricTranslucentShadow).
namespace rocks::render {

namespace {

// 행에 반투명 그리기 항목이 있는가(UE bTranslucentRelevance)다.
bool HasTranslucentDraw(const RenderScene& scene, uint32 row) noexcept {
    for (const DrawItemKey& item : scene.DrawItems(row)) {
        if (item.pass == MeshPass::Translucent) {
            return true;
        }
    }

    return false;
}

// 그림자를 드리우는 것 하나다(인스턴스 또는 지형 행).
struct TranslucentShadowCaster {
    const BoxSphereBounds<double>* bounds = nullptr;
    uint32 instanceRow = 0;
    uint32 terrainRow = NoTerrainRow;
};

} // namespace

Result<void> Renderer::BuildTranslucentShadows(const RenderScene& scene) noexcept {
    translucentShadows_.shadows.Clear();
    translucentShadows_.atlasCount = 0;
    translucentShadows_.atlasSize = shadowSettings_.translucentAtlasSize;
    translucentShadows_.dropped = 0;
    const RenderLightTable& lights = scene.Lights();
    const Span<const RenderViewResult> views = Views();

    // 그림자 광원(이번 프레임 배치된 그림자 view가 있는 광원 — 그림자 목록 순서, 중복 없음)이다.
    Array<uint32> lightRows(*allocator_);
    for (const ShadowViewSetup& setup : shadows_.views) {
        if (!setup.placed || !lights.Desc(setup.lightRow).castTranslucentShadows) {
            continue;
        }

        bool seen = false;
        for (const uint32 row : lightRows) {
            seen = seen || row == setup.lightRow;
        }

        if (!seen) {
            if (auto pushed = lightRows.TryPushBack(setup.lightRow); !pushed) {
                return pushed;
            }
        }
    }

    if (lightRows.IsEmpty()) {
        return Result<void>::Success();
    }

    // 보이는 반투명 시전 인스턴스와 지형(capture view 제외)이다.
    const RenderTerrainTable& terrains = scene.Terrains();
    Array<bool> marked(*allocator_);
    if (auto resized = marked.TryResize(scene.RowCount()); !resized) {
        return resized;
    }

    Array<bool> markedTerrain(*allocator_);
    if (auto resized = markedTerrain.TryResize(terrains.RowCount()); !resized) {
        return resized;
    }

    for (const RenderViewResult& view : views) {
        if (view.reflectionCapture) {
            continue;
        }

        for (const uint32 row : view.visibleRows) {
            if ((scene.Flags(row) & RenderInstanceCastVolumetricTranslucentShadow) != 0 &&
                HasTranslucentDraw(scene, row)) {
                marked[row] = true;
            }
        }

        // 편집 표시(45.2.14절)는 그림자를 바꾸지 않으므로 그리기 항목이 아니라 원래 머티리얼을
        // 본다.
        for (const uint32 row : view.visibleTerrain) {
            const uint32 cell = terrains.LodCell(row);
            const TerrainRenderDesc& desc = terrains.Desc(row);
            if (!desc.castVolumetricTranslucentShadow || markedTerrain[row] ||
                cell == NoTerrainLodCell || cell >= view.terrainLods.Size()) {
                continue;
            }

            const TerrainMaterialPick pick = terrains.ChooseMaterial(
                row, TerrainDrawLod(desc, view.terrainLods[cell]), materials_);
            markedTerrain[row] = pick.outcome == TerrainMaterialOutcome::Draw &&
                                 pick.material->traits.domain != MaterialDomain::Volume &&
                                 TranslucentPassNeeded(pick.material->traits);
        }
    }

    // 인스턴스 행 오름차순 뒤에 지형 행 오름차순이다.
    Array<TranslucentShadowCaster> casters(*allocator_);
    for (uint32 row = 0; row < scene.RowCount(); ++row) {
        if (marked[row]) {
            if (auto pushed = casters.TryPushBack({&scene.WorldBounds(row), row, NoTerrainRow});
                !pushed) {
                return pushed;
            }
        }
    }

    for (uint32 row = 0; row < terrains.RowCount(); ++row) {
        if (markedTerrain[row]) {
            if (auto pushed = casters.TryPushBack({&terrains.Desc(row).bounds, 0, row}); !pushed) {
                return pushed;
            }
        }
    }

    for (const uint32 lightRow : lightRows) {
        const RenderLightDesc& light = lights.Desc(lightRow);
        for (const TranslucentShadowCaster& caster : casters) {
            const BoxSphereBounds<double>& bounds = *caster.bounds;
            // local 광원은 반경 구와 겹치는 물체만이다(UE 광원-프리미티브 상호작용).
            if (light.kind != RenderLightKind::Directional) {
                const double reach = light.attenuationRadius + bounds.sphereRadius;
                const Vec3d offset = bounds.origin - light.position;
                if (Dot(offset, offset) > reach * reach) {
                    continue;
                }
            }

            TranslucentShadowSetup setup;
            setup.lightRow = lightRow;
            setup.instanceRow = caster.instanceRow;
            setup.terrainRow = caster.terrainRow;
            if (!MakeTranslucentShadowProjection(light, bounds.origin, bounds.sphereRadius,
                                                 setup)) {
                continue;
            }

            // 해상도는 view들 가운데 가장 큰 화면 반지름이다(UE MaxDesiredResolution·
            // MaxResolutionFadeAlpha).
            double screenRadius = 0.0;
            for (const RenderViewResult& view : views) {
                if (!view.reflectionCapture) {
                    screenRadius =
                        math::Max(screenRadius, TranslucentShadowScreenRadius(
                                                    view.view, bounds.origin, bounds.sphereRadius));
                }
            }

            const LocalShadowResolution resolution =
                ComputeTranslucentShadowResolution(screenRadius, light.shadowResolutionScale,
                                                   translucentShadows_.atlasSize, shadowSettings_);
            if (resolution.innerResolution == 0) {
                continue;
            }

            setup.innerResolution = resolution.innerResolution;
            setup.fadeAlpha = resolution.fadeAlpha;
            if (auto pushed = translucentShadows_.shadows.TryPushBack(setup); !pushed) {
                return pushed;
            }
        }
    }

    auto packed = PackTranslucentShadowAtlases(*allocator_, translucentShadows_.shadows.View(),
                                               translucentShadows_.atlasSize);
    if (!packed) {
        return Result<void>::Failure(packed.Error());
    }

    translucentShadows_.atlasCount = packed.Value();
    for (const TranslucentShadowSetup& setup : translucentShadows_.shadows) {
        translucentShadows_.dropped += setup.placed ? 0u : 1u;
    }

    // atlas 넘침은 수가 바뀔 때 Warning 한 번이다(52.12절 — 조용히 빠뜨리지 않는다).
    if (translucentShadows_.dropped != lastTranslucentShadowDropped_ &&
        translucentShadows_.dropped > 0) {
        Log::Warning(LogRenderer,
                     "Translucent shadow atlases ({Count} x {Size} texels) are full: {Dropped} "
                     "per-object translucent shadows are not drawn",
                     TranslucentShadowMaxAtlases, translucentShadows_.atlasSize,
                     translucentShadows_.dropped);
    }

    lastTranslucentShadowDropped_ = translucentShadows_.dropped;
    return Result<void>::Success();
}

} // namespace rocks::render
