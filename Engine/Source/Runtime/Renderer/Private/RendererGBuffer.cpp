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

bool RendererGpu::ViewNeedsGBufferD(graphics::Device& device,
                                    Span<const InstanceBatch> batches) noexcept {
    const graphics::DeviceFeatures& features = device.Caps().features;
    for (const InstanceBatch& batch : batches) {
        const MaterialGpu* material = PrepareMaterial(device, batch.material);
        if (material != nullptr && WritesGBufferD(material->gbuffer) &&
            GBufferDrawFailure(*material, true, features) == 0) {
            return true;
        }
    }

    return false;
}

bool RendererGpu::ViewNeedsGBufferE(graphics::Device& device, Span<const InstanceBatch> batches,
                                    bool hasVolumeLightmap, bool layered) noexcept {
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

        // 정점 입력 셰이더가 없는 skinned·입자 묶음은 엔진 기본 머티리얼로 그린다
        // (recordMaterialDraws).
        const MaterialGpu* material = PrepareMaterial(device, batch.material);
        const bool skinnedFallback = batch.skinRow != NoSkinRow && material != nullptr &&
                                     (!material->skinned || !material->morph || !material->cloth);
        const bool particleFallback =
            batch.particleDraw != NoParticleDraw && material != nullptr &&
            material->particles[static_cast<uint32>(
                renderer_->Particles().Draws()[batch.particleDraw].shape)] == nullptr;
        if (skinnedFallback || particleFallback) {
            const MaterialGpu* const fallback =
                PrepareMaterial(device, renderer_->Materials().EngineDefault());
            if (fallback != nullptr && WritesGBufferE(bakedOf(*fallback).volume)) {
                return true;
            }
        }

        if (material != nullptr && WritesGBufferE(usesLightmap ? bakedOf(*material).lightmap
                                                               : bakedOf(*material).volume)) {
            return true;
        }
    }

    return false;
}

bool RendererGpu::LayeredStorageNeedsDepthCopy(graphics::Device& device,
                                               Span<const InstanceBatch> batches) noexcept {
    for (const InstanceBatch& batch : batches) {
        const MaterialGpu* material = PrepareMaterial(device, batch.material);
        if (material != nullptr && material->layeredDepthCompare) {
            return true;
        }
    }

    return false;
}

uint32 RendererGpu::ViewShadingModelMask(graphics::Device& device,
                                         Span<const InstanceBatch> batches, bool layered) noexcept {
    const graphics::DeviceFeatures& features = device.Caps().features;
    uint32 mask = 0;
    for (const InstanceBatch& batch : batches) {
        const MaterialGpu* material = PrepareMaterial(device, batch.material);
        if (material != nullptr &&
            (layered || GBufferDrawFailure(*material, true, features) == 0)) {
            mask |= layered ? material->layeredUse.shadingModels : material->shadingModels;
        }
    }

    return mask;
}

LayeredMaterialUse RendererGpu::ViewLayeredUse(graphics::Device& device,
                                               Span<const InstanceBatch> batches) noexcept {
    LayeredMaterialUse view;
    for (const InstanceBatch& batch : batches) {
        const MaterialGpu* material = PrepareMaterial(device, batch.material);
        if (material == nullptr) {
            continue;
        }

        view.shadingModels |= material->layeredUse.shadingModels;
        view.words = math::Max(view.words, material->layeredUse.words);
        view.writesStorage = view.writesStorage || material->layeredUse.writesStorage;
        view.closures = view.closures || material->layeredUse.closures;
    }

    return view;
}

} // namespace rocks::render
