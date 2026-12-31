#include <Core/Diagnostics/Log.h>
#include <RenderData/SceneChangeList.h>
#include <Renderer/LightGrid.h>
#include <Renderer/RenderMaterialTable.h>
#include <Renderer/RenderTerrainTable.h>
#include <Renderer/Renderer.h>
#include <Renderer/RendererLog.h>
#include <Renderer/TerrainDraws.h>
#include <Renderer/TerrainLod.h>
#include <RendererShaders/RendererShaderTypes.h>

#include "RowInstances.h"

// 물체별 반투명 그림자 프레임이다(Docs/Design/Renderer 52.12절 TLV6c1 — UE
// CreatePerObjectProjectedShadow의 반투명 갈래): 그림자 광원 ∧ castTranslucentShadows와 보이는
// 반투명 인스턴스 ∧ RenderInstanceCastVolumetricTranslucentShadow 쌍마다 구 맞춤 투영·해상도·atlas
// 배치. 투명 지형도 같은 규칙이다(45.2.12절 TNR1d2 — TerrainRenderDesc::
// castVolumetricTranslucentShadow). view마다 그림자 테이블을 광원 데이터 뒤에 붙인다(TLV6c3·c4 —
// self-shadow·불투명 받기).
namespace rocks::render {

namespace {

// 행에 반투명 그리기 항목이 있는가(UE bTranslucentRelevance)다.
bool HasTranslucentDraw(const RenderScene& scene, const DrawRows& rows, uint32 row) noexcept {
    for (RowLods lods(rows, row); !lods.IsDone(); lods.Next()) {
        for (const DrawItemKey& item : scene.LodDrawItems(row, lods.Current().order)) {
            if (item.pass == MeshPass::Translucent) {
                return true;
            }
        }
    }

    return false;
}

// 그림자를 드리우는 것 하나다. 지형이면 terrain.row가 지형 행이고, terrain이 깊이 pass가 그릴
// 항목(처음 본 view의 LOD), lodBlock이 그 view의 LOD 블록 번호다.
struct TranslucentShadowCaster {
    const BoxSphereBounds<double>* bounds = nullptr;
    uint32 instanceRow = 0;
    TerrainDrawItem terrain{.row = NoTerrainRow, .material = {}};
    uint32 lodBlock = 0;

    bool IsTerrain() const noexcept {
        return terrain.row != NoTerrainRow;
    }
};

} // namespace

Result<void> Renderer::BuildTranslucentShadows(const RenderScene& scene,
                                               const GpuScene& gpuScene) noexcept {
    translucentShadows_.shadows.Clear();
    translucentShadows_.batches.Clear();
    translucentShadows_.ranges.Clear();
    translucentShadows_.atlasCount = 0;
    translucentShadows_.atlasSize = shadowSettings_.translucentAtlasSize;
    translucentShadows_.dropped = 0;
    const RenderLightTable& lights = scene.Lights();
    const Span<const RenderViewResult> views = Views();

    // 그림자 광원(이번 프레임 배치된 그림자 view가 있는 광원 — 그림자 목록 순서, 중복 없음)이고, 그
    // 뒤에 가상 그림자로만 읽는 광원(행 순)이다.
    Array<uint32> lightRows(*allocator_);
    const auto addLight = [&lights, &lightRows](uint32 lightRow) noexcept -> Result<void> {
        if (!lights.Desc(lightRow).castTranslucentShadows) {
            return Result<void>::Success();
        }

        for (const uint32 row : lightRows) {
            if (row == lightRow) {
                return Result<void>::Success();
            }
        }

        return lightRows.TryPushBack(lightRow);
    };
    for (const ShadowViewSetup& setup : shadows_.GroupViews(0)) {
        if (setup.placed) {
            if (auto added = addLight(setup.lightRow); !added) {
                return added;
            }
        }
    }

    for (uint32 row = 0; virtualShadows_.HasReaders() && row < lights.RowCount(); ++row) {
        if (lights.IsRowAlive(row) && virtualShadows_.IsRead(row)) {
            if (auto added = addLight(row); !added) {
                return added;
            }
        }
    }

    if (lightRows.IsEmpty()) {
        return Result<void>::Success();
    }

    // 인스턴스 묶음은 local 그림자와 같은 LOD로 그린다(55.6절).
    const InstanceLodSelection* const lods = GroupShadowLods(shadows_.groups[0]);
    // 보이는 반투명 시전 인스턴스와 지형(capture view 제외)이다.
    const RenderTerrainTable& terrains = scene.Terrains();
    Array<bool> marked(*allocator_);
    if (auto resized = marked.TryResize(scene.RowCount()); !resized) {
        return resized;
    }

    // 지형 행마다 드리우는 항목이다(없으면 bounds가 null).
    Array<TranslucentShadowCaster> terrainCasters(*allocator_);
    if (auto resized = terrainCasters.TryResize(terrains.RowCount()); !resized) {
        return resized;
    }

    for (usize viewIndex = 0; viewIndex < views.Size(); ++viewIndex) {
        const RenderViewResult& view = views[viewIndex];
        if (view.reflectionCapture) {
            continue;
        }

        // 이 view가 Polyte로 그리는 물체는 반투명으로 그리지 않는다. 원래 머티리얼이 반투명이고
        // 대체 머티리얼이 불투명한 물체다(Docs/Design/Polyte 12.3.1절).
        for (const uint32 row : view.MeshRows().rows) {
            // 인스턴스 묶음은 합친 경계로 그림자 하나를 갖는다(55.5절 RSI3a).
            if ((scene.Flags(row) & RenderInstanceCastVolumetricTranslucentShadow) != 0 &&
                HasTranslucentDraw(scene, DrawRows({}, nullptr, lods), row)) {
                marked[row] = true;
            }
        }

        // 편집 표시(45.2.14절)는 그림자를 바꾸지 않으므로 그리기 항목이 아니라 원래 머티리얼을
        // 본다.
        for (const uint32 row : view.visibleTerrain) {
            const uint32 cell = terrains.LodCell(row);
            const TerrainRenderDesc& desc = terrains.Desc(row);
            TranslucentShadowCaster& caster = terrainCasters[row];
            if (!desc.castVolumetricTranslucentShadow || caster.IsTerrain() ||
                cell == NoTerrainLodCell || cell >= view.terrainLods.Size()) {
                continue;
            }

            if (FindTerrainTranslucentItem(terrains, materials_, row, view.terrainLods[cell],
                                           caster.terrain)) {
                caster.bounds = &desc.bounds;
                caster.lodBlock = static_cast<uint32>(viewIndex);
            }
        }
    }

    // 인스턴스 행 오름차순 뒤에 지형 행 오름차순이다.
    Array<TranslucentShadowCaster> casters(*allocator_);
    for (uint32 row = 0; row < scene.RowCount(); ++row) {
        if (marked[row]) {
            if (auto pushed = casters.TryPushBack(
                    TranslucentShadowCaster{.bounds = &scene.WorldBounds(row), .instanceRow = row});
                !pushed) {
                return pushed;
            }
        }
    }

    for (const TranslucentShadowCaster& caster : terrainCasters) {
        if (caster.IsTerrain()) {
            if (auto pushed = casters.TryPushBack(caster); !pushed) {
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
            setup.terrainRow = caster.terrain.row;
            if (caster.IsTerrain()) {
                setup.gpuRow = terrains.GpuRow(caster.terrain.row);
            } else if (scene.InstanceGroup(caster.instanceRow) != nullptr) {
                const ElementRange rows = gpuScene.GroupRowsOf(caster.instanceRow);
                setup.gpuRow = rows.count != 0 ? rows.first : NoGpuSceneRow;
                setup.gpuRowCount = rows.count;
            } else {
                setup.gpuRow = gpuScene.GpuRowOf(caster.instanceRow);
            }

            setup.maxAxisScale = TranslucentShadowMaxAxisScale(
                caster.IsTerrain() ? terrains.Desc(caster.terrain.row).localToWorld
                                   : scene.LocalToWorld(caster.instanceRow));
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

    // 배치된 그림자마다 그 인스턴스(또는 지형)의 Translucent 묶음이다(52.12절 TLV6c2 — 깊이 pass가
    // 같은 항목을 반투명 그림자 깊이 셰이더로 그린다). 정렬 기준 위치는 view 0 카메라다(덧셈
    // blend라 순서는 결과를 바꾸지 않는다).
    if (auto resized = translucentShadows_.ranges.TryResize(translucentShadows_.shadows.Size());
        !resized) {
        return resized;
    }

    const Vec3d sortOrigin = views.IsEmpty() ? Vec3d() : views[0].view.cameraLocation;
    const double lodDistanceFactor = views.IsEmpty() ? 1.0 : views[0].view.lodDistanceFactor;
    const Mat4d viewToClip = views.IsEmpty() ? Mat4d::Identity() : views[0].view.viewToClip;
    particles_.BeginView(
        ParticleSortView{sortOrigin, Vec3d(1.0, 0.0, 0.0), false, lodDistanceFactor, viewToClip});
    uint32 undrawn = 0;
    for (usize index = 0; index < translucentShadows_.shadows.Size(); ++index) {
        const TranslucentShadowSetup& setup = translucentShadows_.shadows[index];
        TranslucentShadowBatches& range = translucentShadows_.ranges[index];
        range = TranslucentShadowBatches{};
        if (!setup.placed) {
            continue;
        }

        range.offset = static_cast<uint32>(translucentShadows_.batches.Size());
        // 지형은 드리우는 항목 하나를 처음 본 view의 LOD 블록으로 그린다(메시 행이 없다).
        const bool terrain = setup.terrainRow != NoTerrainRow;
        TerrainBatchSource terrainBatch;
        if (terrain) {
            const TranslucentShadowCaster& caster = terrainCasters[setup.terrainRow];
            terrainBatch = {&terrains, Span<const TerrainDrawItem>(&caster.terrain, 1),
                            caster.lodBlock};
        }

        auto appended = AppendTranslucentBatches(
            scene, gpuScene,
            DrawRows(Span<const uint32>(&setup.instanceRow, terrain ? 0 : 1), nullptr, lods),
            MeshPass::Translucent, sortOrigin, maxInstanceIndices_, *allocator_, instanceIndices_,
            translucentShadows_.batches, &instanceCandidates_, 0, &particles_, true, terrainBatch);
        if (!appended) {
            return Result<void>::Failure(appended.Error());
        }

        undrawn += appended.Value();
        range.count = static_cast<uint32>(translucentShadows_.batches.Size()) - range.offset;
    }

    undrawnInstances_ += undrawn;
    if (auto tables = AppendTranslucentShadowTables(lights); !tables) {
        return tables;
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

Result<void> Renderer::AppendTranslucentShadowTables(const RenderLightTable& lights) noexcept {
    const Span<const TranslucentShadowSetup> shadows = translucentShadows_.shadows.View();
    uint32 placedCount = 0;
    for (const TranslucentShadowSetup& setup : shadows) {
        placedCount += setup.placed ? 1u : 0u;
    }

    uint32 overLimit = 0;
    for (usize viewIndex = 0; placedCount > 0 && viewIndex < viewCount_; ++viewIndex) {
        RenderViewResult& result = views_[viewIndex];
        ViewLightGrid& grid = result.lightGrid;
        const usize start = grid.forwardLightData.Size();
        const usize needed = static_cast<usize>(placedCount) * TranslucentShadowFloat4Count;
        if (start + needed > maxLightGridEntries_) {
            ++overLimit;
            continue;
        }

        if (auto resized = grid.forwardLightData.TryResize(start + needed); !resized) {
            return resized;
        }

        usize at = start;
        for (const TranslucentShadowSetup& setup : shadows) {
            if (!setup.placed) {
                continue;
            }

            RenderLightDesc desc = lights.Desc(setup.lightRow);
            desc.color = lights.LightingColor(setup.lightRow);
            PackTranslucentShadowData(setup, desc, result.view.cameraLocation,
                                      translucentShadows_.atlasSize, &grid.forwardLightData[at]);
            at += TranslucentShadowFloat4Count;
        }

        result.constants.forwardLightCounts.w = placedCount;
        result.constants.lightGridSize.w = static_cast<uint32>(start);
        // 광원 칸 10.z·w: 그 광원의 반투명 그림자 첫 float4 위치·수(목록이 광원 순서로 모여
        // 있다)다.
        const auto mark = [&](usize slot, uint32 lightRow) noexcept {
            uint32 first = 0;
            uint32 count = 0;
            uint32 index = 0;
            for (const TranslucentShadowSetup& setup : shadows) {
                if (!setup.placed) {
                    continue;
                }

                if (setup.lightRow == lightRow) {
                    first = count == 0 ? index : first;
                    ++count;
                }

                ++index;
            }

            shader::ShaderFloat4& cell = grid.forwardLightData[slot * ForwardLightFloat4Count + 10];
            cell.z = static_cast<float>(start +
                                        static_cast<usize>(first) * TranslucentShadowFloat4Count);
            cell.w = static_cast<float>(count);
        };
        usize slot = 0;
        for (const uint32 row : result.lights.directional) {
            mark(slot++, row);
        }

        for (uint32 index = 0; index < grid.localCount; ++index) {
            mark(slot++, result.lights.local[index]);
        }
    }

    if (overLimit != lastTranslucentShadowOverLimit_ && overLimit > 0) {
        Log::Warning(LogRenderer,
                     "{Count} views cannot fit {Shadows} translucent shadows in the light data "
                     "buffer (device typed buffer of {Limit} elements) and draw without them",
                     overLimit, placedCount, maxLightGridEntries_);
    }

    lastTranslucentShadowOverLimit_ = overLimit;
    return Result<void>::Success();
}

} // namespace rocks::render
