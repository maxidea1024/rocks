#include <Core/Diagnostics/Log.h>
#include <Renderer/HeterogeneousVolumeShadow.h>
#include <Renderer/HeterogeneousVolumeVoxelGrid.h>
#include <Renderer/Renderer.h>
#include <Renderer/RendererLog.h>

// HV 그림자 맵의 프레임 CPU 단계다(Docs/Design/Renderer 47.5e절 HV6a·HV6b — UE
// RenderAdaptiveVolumetricShadowMapWithLiveShading의 광원 고르기·맵 설정). GPU 맵 pass는
// RendererHeterogeneousVolume.cpp다.

namespace rocks::render {

Result<void> Renderer::AddVirtualShadowShapes(const RenderLightTable& lights, usize viewIndex,
                                              Array<ShadowViewSetup>& shapes) const noexcept {
    const RenderViewResult& view = views_[viewIndex];
    const auto add = [&](uint32 row) noexcept -> Result<void> {
        const RenderLightDesc& light = lights.Desc(row);
        if (!light.castVolumetricShadow ||
            virtualShadows_.LightOf(row, viewIndex) == NoVirtualShadow) {
            return Result<void>::Success();
        }

        if (light.kind == RenderLightKind::Directional) {
            const RenderLightDesc sun =
                ApplyLightShadowRule(light, ResolveLightShadowRule(light, shadowSettings_.unbuilt,
                                                                   view.readsStaticShadows));
            CsmCascade cascades[MaxShadowCascades];
            const uint32 count = ComputeCsmCascades(view.view, sun, shadowSettings_, cascades);
            for (uint32 cascade = 0; cascade < count; ++cascade) {
                if (auto pushed = shapes.TryPushBack(
                        MakeCascadeShadow(sun, row, static_cast<uint32>(viewIndex), cascade,
                                          cascades[cascade], shadowSettings_));
                    !pushed) {
                    return pushed;
                }
            }

            return Result<void>::Success();
        }

        // 해상도는 타일 테두리의 폭에만 쓰인다. 맵의 해상도는 이종 볼륨 설정이 정한다.
        const uint32 resolution = shadowSettings_.maxResolution;
        if (light.kind == RenderLightKind::Spot) {
            return shapes.TryPushBack(
                MakeSpotShadow(light, row, resolution, 1.0f, shadowSettings_));
        }

        for (uint32 face = 0; face < ShadowPointFaceCount; ++face) {
            if (auto pushed = shapes.TryPushBack(
                    MakePointFaceShadow(light, row, face, resolution, 1.0f, shadowSettings_));
                !pushed) {
                return pushed;
            }
        }

        return Result<void>::Success();
    };
    for (const uint32 row : view.lights.directional) {
        if (auto added = add(row); !added) {
            return added;
        }
    }

    for (uint32 index = 0; index < view.lightGrid.localCount; ++index) {
        if (auto added = add(view.lights.local[index]); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

Result<void> Renderer::BuildHeterogeneousVolumeShadows(const RenderScene& scene) noexcept {
    uint32 overLimit = 0;
    uint32 setupFailures = 0;
    uint32 avsmTooLarge = 0;
    uint32 cameraSetupFailures = 0;
    uint32 cameraTooLarge = 0;
    const auto volumesWanted = [this](const RenderViewResult& result) noexcept {
        return HeterogeneousVolumesWanted(heterogeneousVolume_, result.view,
                                          result.reflectionCapture) &&
               !result.skyLightCapture;
    };
    // voxel 격자(47.5f절 HV7b1 — UE CollectHeterogeneousVolumeMeshBatches Shadows)는 장면 렌더마다
    // 하나다: HV를 그리는 view들의 목록(view 순서)으로 정한다. 격자 pipeline이 아니면 빈 격자다.
    const bool gridPipeline = HeterogeneousVolumeShadowPipelineGrid(heterogeneousVolume_);
    heterogeneousVolumeGrid_.volumes.Clear();
    heterogeneousVolumeGrid_.views.Clear();
    heterogeneousVolumeGrid_.topResolution = IntVec3(0, 0, 0);
    if (gridPipeline) {
        Array<HeterogeneousVolumeVoxelGridSource> sources(*allocator_);
        for (usize viewIndex = 0; viewIndex < viewCount_; ++viewIndex) {
            const RenderViewResult& result = views_[viewIndex];
            if (!volumesWanted(result) || result.heterogeneousVolumes.volumes.IsEmpty()) {
                continue;
            }

            if (auto pushed = sources.TryPushBack(
                    HeterogeneousVolumeVoxelGridSource{&result.view, &result.heterogeneousVolumes});
                !pushed) {
                return pushed;
            }
        }

        if (auto setup = SetupHeterogeneousVolumeVoxelGrid(heterogeneousVolume_, sources.View(),
                                                           heterogeneousVolumeGrid_);
            !setup) {
            return setup;
        }
    }

    const HeterogeneousVolumeVoxelGrid* voxelGrid =
        gridPipeline ? &heterogeneousVolumeGrid_ : nullptr;
    Array<ShadowViewSetup> shapes(*allocator_);
    for (usize viewIndex = 0; viewIndex < viewCount_; ++viewIndex) {
        RenderViewResult& result = views_[viewIndex];
        const bool wanted = volumesWanted(result);
        Span<const ShadowViewSetup> shadowViews = shadows_.GroupViews(result.shadowGroup);
        if (wanted && heterogeneousVolume_.shadows &&
            virtualShadows_.NumberOf(viewIndex) != NoVirtualShadow) {
            shapes.Clear();
            if (auto copied = shapes.TryAppend(shadowViews); !copied) {
                return copied;
            }

            if (auto added = AddVirtualShadowShapes(scene.Lights(), viewIndex, shapes); !added) {
                return added;
            }

            shadowViews = shapes.View();
        }

        if (auto built = BuildHeterogeneousVolumeShadowView(
                scene.HeterogeneousVolumes(), scene.Lights(), result.lights, result.lightGrid,
                shadowViews, static_cast<uint32>(viewIndex), heterogeneousVolume_, result.view,
                wanted, result.heterogeneousVolumeShadows, voxelGrid);
            !built) {
            return built;
        }

        setupFailures += result.heterogeneousVolumeShadows.setupFailures;
        // 반투명 합성 카메라 맵(47.5e절 HV6c1·HV6c2)은 HV를 그리는 view만이다.
        if (auto camera = BuildHeterogeneousVolumeCameraMap(
                heterogeneousVolume_, result.view, result.heterogeneousVolumes,
                wanted && !result.heterogeneousVolumes.volumes.IsEmpty(),
                result.heterogeneousVolumeShadows, voxelGrid);
            !camera) {
            return camera;
        }

        cameraSetupFailures += result.heterogeneousVolumeShadows.cameraSetupFailures;
        if (auto appended = AppendHeterogeneousVolumeShadowRecords(
                result.heterogeneousVolumeShadows, maxLightGridEntries_,
                result.lightGrid.forwardLightData, overLimit);
            !appended) {
            return appended;
        }

        avsmTooLarge += result.heterogeneousVolumeShadows.avsmTooLarge;
        cameraTooLarge += result.heterogeneousVolumeShadows.cameraTooLarge;
    }

    if (overLimit != lastHeterogeneousVolumeShadowOverLimit_ && overLimit > 0) {
        Log::Warning(LogRenderer,
                     "{Count} heterogeneous volume shadow maps do not fit the light data buffer "
                     "(device typed buffer of {Limit} elements) and their lights are drawn without "
                     "heterogeneous volume shadows",
                     overLimit, maxLightGridEntries_);
    }

    lastHeterogeneousVolumeShadowOverLimit_ = overLimit;
    if (setupFailures != lastHeterogeneousVolumeShadowSetupFailures_ && setupFailures > 0) {
        Log::Warning(LogRenderer,
                     "{Count} heterogeneous volume shadow maps could not be set up (degenerate "
                     "projection or missing shadow view) and their lights are drawn without "
                     "heterogeneous volume shadows",
                     setupFailures);
    }

    lastHeterogeneousVolumeShadowSetupFailures_ = setupFailures;
    // AVSM 맵 표본 자리 한도(47.5e절 HV6b — PixelOffset 26 bit)다.
    if (avsmTooLarge != lastHeterogeneousVolumeAvsmTooLarge_ && avsmTooLarge > 0) {
        Log::Warning(LogRenderer,
                     "{Count} heterogeneous volume adaptive shadow maps need more than 2^26 "
                     "samples (faces x resolution^2 x sample stride) or a buffer larger than the "
                     "device typed buffer of {Limit} elements, and their lights are drawn without "
                     "heterogeneous volume shadows; lower the shadow resolution or the maximum "
                     "sample count",
                     avsmTooLarge, maxLightGridEntries_);
    }

    lastHeterogeneousVolumeAvsmTooLarge_ = avsmTooLarge;
    // 반투명 합성 카메라 맵(47.5e절 HV6c1)이다.
    if (cameraSetupFailures > 0 && !heterogeneousVolumeCameraSetupReported_) {
        heterogeneousVolumeCameraSetupReported_ = true;
        Log::Warning(LogRenderer,
                     "A heterogeneous volume camera map for compositing with translucency "
                     "could not be set up (orthographic view or degenerate projection); "
                     "translucency in that view ignores heterogeneous volumes (reported once)");
    }

    if (cameraTooLarge != lastHeterogeneousVolumeCameraTooLarge_ && cameraTooLarge > 0) {
        Log::Warning(LogRenderer,
                     "{Count} heterogeneous volume camera maps need more than 2^26 samples or a "
                     "buffer larger than the device typed buffer of {Limit} elements, and "
                     "translucency in those views ignores heterogeneous volumes",
                     cameraTooLarge, maxLightGridEntries_);
    }

    lastHeterogeneousVolumeCameraTooLarge_ = cameraTooLarge;
    return Result<void>::Success();
}

} // namespace rocks::render
