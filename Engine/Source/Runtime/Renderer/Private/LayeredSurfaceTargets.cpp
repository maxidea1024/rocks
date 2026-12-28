#include <Renderer/LayeredSurfaceTargets.h>

#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <RendererShaders/RendererShaderTypes.h>
#include <Renderer/RendererGpu.h>
#include <Shared/LayeredSurfaceLayout.h>
#include <Shared/ShadingModelDefinitions.h>

namespace rocks::render {

static_assert(LayeredBasePassTargets == 1 + LayeredTargetWords + 1,
              "the layered base pass writes the scene color, the target words and the top layer");
static_assert(LayeredStaticShadowTarget == LayeredBasePassTargets &&
                  LayeredBasePassTargetsWithStaticShadow == LayeredStaticShadowTarget + 1 &&
                  LayeredStaticShadowTarget == RendererGBufferETarget,
              "both deferred storages write the static shadow channels to the same target");

DeferredStorage SelectDeferredStorage(uint32 renderPaths, bool pixelStores,
                                      bool preferLayered) noexcept {
    const bool gbuffer = (renderPaths & shader::ShaderRenderPathDeferred) != 0;
    const bool layered = (renderPaths & shader::ShaderRenderPathDeferredLayered) != 0;
    if (layered && pixelStores && (preferLayered || !gbuffer)) {
        return DeferredStorage::LayeredSurface;
    }

    return gbuffer ? DeferredStorage::GBuffer : DeferredStorage::None;
}

uint32 LayeredSurfaceWords(uint32 shadingModels) noexcept {
    return (shadingModels & static_cast<uint32>(SHADINGMODEL_LAYERED_FOUR_WORD_MASK)) != 0
               ? LayeredTargetWords + 1
               : LayeredTargetWords;
}

bool WritesLayeredStorage(uint32 shadingModels) noexcept {
    return (shadingModels & static_cast<uint32>(SHADINGMODEL_LAYERED_STORAGE_MASK)) != 0;
}

LayeredMaterialUse GetLayeredMaterialUse(uint32 shadingModels,
                                         const material::MaterialSurfaceLayout& surface) noexcept {
    LayeredMaterialUse use;
    use.closures = surface.layeredShadingModels != 0;
    if (use.closures) {
        use.shadingModels = surface.layeredShadingModels;
        use.words = math::Max(static_cast<uint32>(surface.uintPerPixel), LayeredTargetWords);
        use.writesStorage = use.words > LayeredTargetWords;
        use.closureCount = math::Max(static_cast<uint32>(surface.closureCount), 1u);
    } else {
        use.shadingModels = shadingModels;
        use.words = LayeredSurfaceWords(shadingModels);
        use.writesStorage = WritesLayeredStorage(shadingModels);
    }

    return use;
}

uint32 LayeredSurfaceSlices(uint32 words, bool staticShadow) noexcept {
    return LayeredExtraWordSlice + math::Max(words, LayeredTargetWords) - LayeredTargetWords +
           (staticShadow ? 1u : 0u);
}

void SetLayeredBasePassColorTargets(graphics::PipelineDesc& state, bool staticShadowAttached,
                                    bool staticShadowWritten) noexcept {
    state.colorTargetCount =
        staticShadowAttached ? LayeredBasePassTargetsWithStaticShadow : LayeredBasePassTargets;
    state.colorFormats[0] = RendererSceneColorFormat;
    for (uint32 target = 1; target < state.colorTargetCount; ++target) {
        state.colorFormats[target] = LayeredSurfaceFormat;
    }

    if (staticShadowAttached) {
        state.blend[LayeredStaticShadowTarget].writeMask =
            staticShadowWritten ? graphics::ColorWriteMask::All : graphics::ColorWriteMask::None;
    }
}

Result<LayeredSurfaceTargets> CreateLayeredSurfaceTargets(RenderGraph& graph, IntVec2 extent,
                                                          uint32 words,
                                                          bool staticShadow) noexcept {
    if (extent.x <= 0 || extent.y <= 0) {
        return Result<LayeredSurfaceTargets>::Failure(ErrorCode::InvalidArgument);
    }

    LayeredSurfaceTargets targets;
    targets.sliceCount = LayeredSurfaceSlices(words, staticShadow);
    targets.staticShadowSlice = staticShadow ? targets.sliceCount - 1 : 0;
    graphics::TextureDesc desc;
    desc.dimension = graphics::TextureDimension::Texture2DArray;
    desc.width = static_cast<uint32>(extent.x);
    desc.height = static_cast<uint32>(extent.y);
    desc.arraySize = targets.sliceCount;
    desc.format = LayeredSurfaceFormat;
    desc.usage = graphics::TextureUsage::RenderTarget | graphics::TextureUsage::Storage;
    auto surface = graph.CreateTexture(desc, "LayeredSurface");
    if (!surface) {
        return Result<LayeredSurfaceTargets>::Failure(surface.Error());
    }

    targets.surface = surface.Value();
    graphics::TextureViewDesc storageDesc;
    storageDesc.firstSlice = LayeredStorageFirstSlice;
    // 정적 그림자 장은 렌더 타깃이라 저장 view에서 뺀다.
    const uint32 storageEnd = staticShadow ? targets.staticShadowSlice : targets.sliceCount;
    storageDesc.sliceCount = storageEnd - LayeredStorageFirstSlice;
    storageDesc.mipCount = 1;
    storageDesc.access = graphics::ViewAccess::ReadWrite;
    auto storage = graph.CreateTextureView(targets.surface, storageDesc);
    if (!storage) {
        return Result<LayeredSurfaceTargets>::Failure(storage.Error());
    }

    targets.storage = storage.Value();
    graphics::TextureDesc topDesc = desc;
    topDesc.dimension = graphics::TextureDimension::Texture2D;
    topDesc.arraySize = 1;
    topDesc.usage = graphics::TextureUsage::RenderTarget;
    auto topLayer = graph.CreateTexture(topDesc, "LayeredTopLayer");
    if (!topLayer) {
        return Result<LayeredSurfaceTargets>::Failure(topLayer.Error());
    }

    targets.topLayer = topLayer.Value();
    return Result<LayeredSurfaceTargets>::Success(Move(targets));
}

} // namespace rocks::render
