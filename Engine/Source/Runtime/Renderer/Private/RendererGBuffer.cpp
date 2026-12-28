#include <Renderer/RendererGpu.h>

#include <Core/Diagnostics/Log.h>
#include <Graphics/Device.h>
#include <Renderer/Renderer.h>
#include <Renderer/RendererLog.h>
#include <RendererShaders/RendererShaderTypes.h>
#include <Shared/ShadingModelDefinitions.h>

// GBuffer D 판정과 거부다(Docs/Design/Renderer 32.3절 RS9a1).
namespace rocks::render {

// 셰이더 공용 정의(Shared/ShadingModelDefinitions.h — HLSL 전처리)와 C++ 번호표·집합이 같아야 한다.
static_assert(
    SHADINGMODEL_UNLIT == static_cast<uint32>(ShadingModel::Unlit) &&
        SHADINGMODEL_DEFAULT_LIT == static_cast<uint32>(ShadingModel::DefaultLit) &&
        SHADINGMODEL_SUBSURFACE == static_cast<uint32>(ShadingModel::Subsurface) &&
        SHADINGMODEL_CLEAR_COAT == static_cast<uint32>(ShadingModel::ClearCoat) &&
        SHADINGMODEL_SUBSURFACE_PROFILE == static_cast<uint32>(ShadingModel::SubsurfaceProfile) &&
        SHADINGMODEL_TWOSIDED_FOLIAGE == static_cast<uint32>(ShadingModel::TwoSidedFoliage) &&
        SHADINGMODEL_HAIR == static_cast<uint32>(ShadingModel::Hair) &&
        SHADINGMODEL_CLOTH == static_cast<uint32>(ShadingModel::Cloth) &&
        SHADINGMODEL_EYE == static_cast<uint32>(ShadingModel::Eye) &&
        SHADINGMODEL_SINGLE_LAYER_WATER == static_cast<uint32>(ShadingModel::SingleLayerWater) &&
        SHADINGMODEL_THIN_TRANSLUCENT == static_cast<uint32>(ShadingModel::ThinTranslucent) &&
        SHADINGMODEL_TOON == static_cast<uint32>(ShadingModel::Toon),
    "shader shading model numbers must match RenderData ShadingModel");
static_assert(static_cast<uint32>(SHADINGMODEL_CUSTOM_DATA_MASK) == GBufferCustomDataShadingModels,
              "the shader GBuffer D model set must match GBufferCustomDataShadingModels");
static_assert(static_cast<uint32>(SHADINGMODEL_SUBSURFACE_SHADOW_MASK) ==
                  SubsurfaceShadowShadingModels,
              "the shader SSS shadow model set must match SubsurfaceShadowShadingModels");
static_assert(RendererGBufferDTarget + 1 == GBufferPassTargetsWithCustomData,
              "GBuffer D is the target after GBuffer C");
static_assert(RendererGBufferETarget + 1 == GBufferPassTargetsWithStaticShadow,
              "GBuffer E is the last GBuffer base pass target");

bool ClearCoatBottomNormalMismatch(const material::MaterialShaderTraitsFixed& traits,
                                   bool rendererClearCoatBottomNormal) noexcept {
    const uint32 clearCoat = 1u << static_cast<uint32>(ShadingModel::ClearCoat);
    return (traits.shadingModels & clearCoat) != 0 &&
           traits.clearCoatBottomNormal != rendererClearCoatBottomNormal;
}

bool IrisNormalMismatch(const material::MaterialShaderTraitsFixed& traits,
                        bool rendererIrisNormal) noexcept {
    const uint32 eye = 1u << static_cast<uint32>(ShadingModel::Eye);
    return (traits.shadingModels & eye) != 0 && traits.irisNormal != rendererIrisNormal;
}

bool ForwardScreenSpaceReflectionsMismatch(const material::MaterialShaderTraitsFixed& traits,
                                           bool rendererForwardScreenSpaceReflections) noexcept {
    using material::ForwardScreenSpaceReflectionUse;
    return traits.forwardScreenSpaceReflections != ForwardScreenSpaceReflectionUse::None &&
           (traits.forwardScreenSpaceReflections == ForwardScreenSpaceReflectionUse::On) !=
               rendererForwardScreenSpaceReflections;
}

uint8 GBufferDrawFailureOf(bool noGBufferPass, bool writesD, bool passHasD,
                           bool independentBlend) noexcept {
    if (noGBufferPass) {
        return GBufferDrawFailureNoPass;
    }

    if (!writesD) {
        return 0;
    }

    // 타깃별 쓰기 mask가 없으면 D를 쓰는 PS와 쓰지 않는 PS가 한 pass에 섞일 수 없다(대체 없음 —
    // Unsupported).
    if (!independentBlend) {
        return GBufferDrawFailureNoIndependentBlend;
    }

    return passHasD ? uint8{0} : GBufferDrawFailureMissingTarget;
}

void SetBasePassColorTargets(graphics::PipelineDesc& state, bool gbuffer,
                             GBufferOptionalTargets attached,
                             GBufferOptionalTargets written) noexcept {
    constexpr uint32 RequiredTargets = 4;
    state.colorTargetCount = 1;
    state.colorFormats[0] = RendererSceneColorFormat;
    if (!gbuffer) {
        return;
    }

    state.colorTargetCount = attached.staticShadow ? GBufferPassTargetsWithStaticShadow
                             : attached.customData ? GBufferPassTargetsWithCustomData
                                                   : RequiredTargets;
    state.colorFormats[1] = RendererGBufferAFormat;
    state.colorFormats[2] = RendererGBufferBFormat;
    state.colorFormats[3] = RendererGBufferCFormat;
    const auto attach = [&state](uint32 target, bool isWritten) noexcept {
        state.colorFormats[target] = RendererGBufferDFormat;
        state.blend[target].writeMask =
            isWritten ? graphics::ColorWriteMask::All : graphics::ColorWriteMask::None;
    };
    if (attached.customData || attached.staticShadow) {
        attach(RendererGBufferDTarget, written.customData);
    }

    if (attached.staticShadow) {
        attach(RendererGBufferETarget, written.staticShadow);
    }
}

bool RendererGpu::WritesGBufferD(const MaterialPassShaders& shaders) noexcept {
    return shaders.ready && (shaders.pixelRenderTargetMask & (1u << RendererGBufferDTarget)) != 0;
}

bool RendererGpu::WritesGBufferE(const MaterialPassShaders& shaders) noexcept {
    return shaders.ready && (shaders.pixelRenderTargetMask & (1u << RendererGBufferETarget)) != 0;
}

StaticShadowCaps RendererGpu::StaticShadowCapsFor(const graphics::Device& device) const noexcept {
    if (project_ == nullptr) {
        return {};
    }

    const shader::ShaderFormatFacts& facts = project_->Library().Facts();
    const graphics::DeviceCaps& deviceCaps = device.Caps();
    const DeferredStorage storage = SelectDeferredStorage(
        facts.renderPaths, deviceCaps.features.pixelStores, desc_.layeredSurfaceStorage);
    StaticShadowSupport support;
    support.staticLighting = facts.staticLighting;
    support.formatColorTargets = facts.limits.renderTargets;
    support.deviceColorTargets = deviceCaps.limits.colorAttachments;
    support.independentBlend = deviceCaps.features.independentBlend;
    return ResolveStaticShadowCaps(storage, support);
}

uint8 RendererGpu::GBufferDrawFailure(const MaterialGpu& material, bool passHasD,
                                      const graphics::DeviceFeatures& features) noexcept {
    return GBufferDrawFailureOf(material.gbufferUnsupported, WritesGBufferD(material.gbuffer),
                                passHasD, features.independentBlend);
}

void RendererGpu::ReportGBufferDrawFailure(MaterialGpu& material, uint8 failure) noexcept {
    if ((material.gbufferFailuresReported & failure) != 0) {
        return;
    }

    material.gbufferFailuresReported =
        static_cast<uint8>(material.gbufferFailuresReported | failure);
    const char* reason =
        failure == GBufferDrawFailureNoPass ? "the shader format has no GBuffer pass for its "
                                              "GBuffer D shading models (fewer than 5 "
                                              "render targets) - draw it in Forward+ views"
        : failure == GBufferDrawFailureNoIndependentBlend
            ? "the device has no independent blend, which GBuffer D needs"
            : "its GBuffer shader writes GBuffer D but the view's base pass has no GBuffer D";
    Log::Error(LogRenderer,
               "Render material {Index}:{Generation} is not drawn in Deferred views: {Reason}",
               material.id.slot.index, material.id.slot.generation, reason);
}

bool RendererGpu::ViewNeedsGBufferD(graphics::Device& device, Span<const InstanceBatch> batches,
                                    Span<const TerrainDrawItem> terrain) noexcept {
    const graphics::DeviceFeatures& features = device.Caps().features;
    for (const InstanceBatch& batch : batches) {
        const MaterialGpu* material = PrepareMaterial(device, batch.material);
        if (material != nullptr && WritesGBufferD(material->gbuffer) &&
            GBufferDrawFailure(*material, true, features) == 0) {
            return true;
        }
    }

    // 지형 base 그리기는 지형 pass 묶음(대체면 엔진 기본 머티리얼)의 GBuffer PS다(45.2.10절).
    for (const TerrainDrawItem& item : terrain) {
        if (item.pass != MeshPass::BasePass) {
            continue;
        }

        const TerrainMaterialPasses passes = TerrainPassesOf(device, item.material);
        if (passes.passes != nullptr && WritesGBufferD(passes.passes->gbuffer) &&
            GBufferDrawFailure(*passes.passes, true, features) == 0) {
            return true;
        }
    }

    return false;
}

bool RendererGpu::ViewNeedsGBufferE(graphics::Device& device, Span<const InstanceBatch> batches,
                                    Span<const TerrainDrawItem> terrain, bool hasVolumeLightmap,
                                    bool layered) noexcept {
    if (!StaticShadowCapsFor(device).deferred) {
        return false;
    }

    const auto bakedOf =
        [layered](const MaterialGpu& material) noexcept -> const StaticLightingPassShaders& {
        return layered ? material.layeredGBufferBaked : material.gbufferBaked;
    };
    for (const InstanceBatch& batch : batches) {
        const bool usesLightmap = !batch.lightmapAtlas.IsNull();
        if (!usesLightmap && !hasVolumeLightmap) {
            continue;
        }

        // 그리기와 같은 셰이더 묶음을 고른다(recordMaterialDraws). 정점을 옮기는 묶음과 입자는 그
        // 정점 입력의 것이고, 없으면 엔진 기본 머티리얼의 것이다.
        const MaterialGpu* material = PrepareMaterial(device, batch.material);
        const MaterialGpu* passes = material;
        const auto formPasses = [&](const auto& formOf) noexcept -> const MaterialGpu* {
            if (material != nullptr && formOf(*material) == nullptr) {
                material = PrepareMaterial(device, renderer_->Materials().EngineDefault());
            }

            return material != nullptr ? formOf(*material) : nullptr;
        };
        const Optional<DeformedMeshInput> deformedInput =
            DeformedInputOf(batch, renderer_->Meshes().Find(batch.mesh));
        if (deformedInput.HasValue()) {
            const uint32 input = static_cast<uint32>(deformedInput.Value());
            passes = formPasses(
                [input](const MaterialGpu& value) noexcept { return value.deformed[input].Get(); });
        } else if (batch.particleDraw != NoParticleDraw) {
            const uint32 shape =
                static_cast<uint32>(renderer_->Particles().Draws()[batch.particleDraw].shape);
            passes = formPasses([shape](const MaterialGpu& value) noexcept {
                return value.particles[shape].Get();
            });
        }

        if (passes != nullptr &&
            WritesGBufferE(usesLightmap ? bakedOf(*passes).lightmap : bakedOf(*passes).volume)) {
            return true;
        }
    }

    // 지형에는 라이트맵이 없어 볼륨 정책만 있다(30.7.7절).
    for (const TerrainDrawItem& item : terrain) {
        if (!hasVolumeLightmap || item.pass != MeshPass::BasePass) {
            continue;
        }

        const TerrainMaterialPasses passes = TerrainPassesOf(device, item.material);
        if (passes.passes != nullptr && WritesGBufferE(bakedOf(*passes.passes).volume)) {
            return true;
        }
    }

    return false;
}

bool RendererGpu::LayeredStorageNeedsDepthCopy(graphics::Device& device,
                                               Span<const InstanceBatch> batches,
                                               Span<const TerrainDrawItem> terrain) noexcept {
    for (const InstanceBatch& batch : batches) {
        const MaterialGpu* material = PrepareMaterial(device, batch.material);
        if (material != nullptr && material->layeredDepthCompare) {
            return true;
        }
    }

    for (const TerrainDrawItem& item : terrain) {
        if (item.pass != MeshPass::BasePass) {
            continue;
        }

        const TerrainMaterialPasses passes = TerrainPassesOf(device, item.material);
        if (passes.passes != nullptr && passes.passes->layeredDepthCompare) {
            return true;
        }
    }

    return false;
}

uint32 RendererGpu::ViewShadingModelMask(graphics::Device& device,
                                         Span<const InstanceBatch> batches,
                                         Span<const TerrainDrawItem> terrain,
                                         bool layered) noexcept {
    const graphics::DeviceFeatures& features = device.Caps().features;
    uint32 mask = 0;
    for (const InstanceBatch& batch : batches) {
        const MaterialGpu* material = PrepareMaterial(device, batch.material);
        if (material != nullptr &&
            (layered || GBufferDrawFailure(*material, true, features) == 0)) {
            mask |= layered ? material->layeredUse.shadingModels : material->shadingModels;
        }
    }

    for (const TerrainDrawItem& item : terrain) {
        if (item.pass != MeshPass::BasePass) {
            continue;
        }

        const TerrainMaterialPasses passes = TerrainPassesOf(device, item.material);
        if (passes.passes != nullptr &&
            (layered || GBufferDrawFailure(*passes.passes, true, features) == 0)) {
            mask |=
                layered ? passes.passes->layeredUse.shadingModels : passes.passes->shadingModels;
        }
    }

    return mask;
}

LayeredMaterialUse RendererGpu::ViewLayeredUse(graphics::Device& device,
                                               Span<const InstanceBatch> batches,
                                               Span<const TerrainDrawItem> terrain) noexcept {
    LayeredMaterialUse view;
    const auto add = [&view](const MaterialGpu* material) noexcept {
        if (material == nullptr) {
            return;
        }

        view.shadingModels |= material->layeredUse.shadingModels;
        view.words = math::Max(view.words, material->layeredUse.words);
        view.writesStorage = view.writesStorage || material->layeredUse.writesStorage;
        view.closures = view.closures || material->layeredUse.closures;
        view.closureCount = math::Max(view.closureCount, material->layeredUse.closureCount);
    };
    for (const InstanceBatch& batch : batches) {
        add(PrepareMaterial(device, batch.material));
    }

    for (const TerrainDrawItem& item : terrain) {
        if (item.pass == MeshPass::BasePass) {
            add(TerrainPassesOf(device, item.material).passes);
        }
    }

    return view;
}

} // namespace rocks::render
