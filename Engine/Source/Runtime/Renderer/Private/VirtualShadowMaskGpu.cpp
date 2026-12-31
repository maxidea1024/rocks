#include <Renderer/VirtualShadowMaskGpu.h>

#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <Renderer/RayShadowGpu.h>
#include <Renderer/RendererLog.h>
#include <RendererShaders/VirtualShadowShaderParameters.h>
#include <RendererShaders/VirtualShadowShaderParameters.shaderparams.h>
#include <RendererShaders/VirtualShadowShaderTypes.h>

#include "EngineComputeDispatch.h"
#include "PostPassHelpers.h"
#include "RayShadowPasses.h"

namespace rocks::render {

namespace virtual_shadow_mask_gpu {

TraceScopeName DirectionalPassName("Renderer.VirtualShadowDirectionalMask");

graphics::PipelineBindingNames DirectionalNames() noexcept {
    graphics::PipelineBindingNames names;
    names.bufferViews[0] = VirtualShadowMapsName;
    names.bufferViews[1] = VirtualShadowLightDataName;
    names.writableTextures[0] = VirtualShadowDirectionalMaskName;
    return names;
}

bool IsInRange(const VirtualShadowRayCounts& counts) noexcept {
    return counts.rays > 0 && counts.rays <= VirtualShadowMaxRays && counts.samples > 0 &&
           counts.samples <= VirtualShadowMaxRaySamples;
}

bool HasInputs(const VirtualShadowMaskInputs& inputs) noexcept {
    return inputs.bindings != nullptr && !inputs.reads.pages.IsNull() &&
           !inputs.reads.pool.IsNull() && !inputs.lightData.IsNull() && !inputs.depth.IsNull() &&
           !inputs.gbufferA.IsNull() && !inputs.gbufferB.IsNull() && !inputs.blueNoise.IsNull() &&
           inputs.renderSize.x > 0 && inputs.renderSize.y > 0 &&
           !inputs.directionalLights.IsEmpty() && IsInRange(inputs.directional);
}

VirtualShadowMaskConstants MakeConstants(const VirtualShadowMaskInputs& inputs,
                                         const VirtualShadowRayCounts& counts, uint32 light,
                                         uint32 layer) noexcept {
    VirtualShadowMaskConstants constants{};
    constants.virtualShadowMaskRun = shader::ShaderUint4{light, layer, inputs.noiseFrame, 0};
    constants.virtualShadowMaskRays = shader::ShaderUint4{counts.rays, counts.samples, 0, 0};
    constants.virtualShadowMaskScale =
        shader::ShaderFloat4{inputs.sourceAngleScale, inputs.screenRayLength, 0.0f, 0.0f};
    return constants;
}

// D를 쓰지 않는 화면은 1 × 1을 묶는다. 셰이더는 투과하는 화소에서만 읽고, 그런 화소가 없다.
Result<GraphTexture> OpacityOf(RenderGraph& graph, const VirtualShadowMaskInputs& inputs) noexcept {
    if (!inputs.gbufferD.IsNull()) {
        return Result<GraphTexture>::Success(inputs.gbufferD);
    }

    return post_pass::AddEmptyTexture(graph, 1, graphics::PixelFormat::RGBA8Unorm,
                                      "VirtualShadowMaskNoOpacity",
                                      graphics::TextureDimension::Texture2DArray);
}

Result<GraphTexture> AddDirectional(RenderGraph& graph, PipelineCache& cache, ShaderSet& shaders,
                                    const VirtualShadowMaskShaders& opened,
                                    const VirtualShadowMaskInputs& inputs) noexcept {
    using Out = Result<GraphTexture>;
    const uint32 layers = static_cast<uint32>(inputs.directionalLights.Size());
    auto mask =
        CreateRayShadowLayers(graph, inputs.renderSize, layers, VirtualShadowDirectionalMaskFormat,
                              "VirtualShadowDirectionalMask");
    if (!mask) {
        return Out::Failure(mask.Error());
    }

    auto opacity = OpacityOf(graph, inputs);
    if (!opacity) {
        return Out::Failure(opacity.Error());
    }

    auto* parameters = graph.AllocateParameters<VirtualShadowDirectionalMaskParameters>();
    if (parameters == nullptr) {
        return Out::Failure(ErrorCode::OutOfMemory);
    }

    parameters->virtualShadowMaps.view = inputs.reads.pages;
    parameters->virtualShadowPool.texture = inputs.reads.pool;
    parameters->virtualShadowLightData.view = inputs.lightData;
    parameters->sceneDepth.texture = inputs.depth;
    parameters->gbufferA.texture = inputs.gbufferA;
    parameters->gbufferB.texture = inputs.gbufferB;
    parameters->gbufferD.texture = opacity.Value();
    parameters->virtualShadowBlueNoise.texture = inputs.blueNoise;
    parameters->virtualShadowDirectionalMask.view = mask.Value().write;
    for (uint32 layer = 0; layer < layers; ++layer) {
        const VirtualShadowMaskConstants constants =
            MakeConstants(inputs, inputs.directional, inputs.directionalLights[layer], layer);
        if (auto added = engine_compute::AddSharedDispatch(
                graph, cache, shaders, opened.directional.entry, *opened.directional.map,
                DirectionalNames(), parameters, constants, *inputs.bindings,
                opened.directionalSlots, post_pass::GroupsOf(inputs.renderSize),
                DirectionalPassName);
            !added) {
            return Out::Failure(added.Error());
        }
    }

    return Out::Success(mask.Value().texture);
}

} // namespace virtual_shadow_mask_gpu

Result<void> OpenVirtualShadowMask(Allocator& allocator, ShaderSet& shaders,
                                   const SharedConstantSlotTable& slots,
                                   VirtualShadowMaskShaders& out) noexcept {
    auto pass = post_pass::OpenPass(
        allocator, shaders, VirtualShadowDirectionalMaskComputeType, 0,
        shader::ShaderParameterLayoutOf<VirtualShadowDirectionalMaskParameters>(),
        virtual_shadow_mask_gpu::DirectionalNames());
    if (!pass) {
        return Result<void>::Failure(pass.Error());
    }

    if (!shaders.EntryFeaturesSupported(pass.Value().entry)) {
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    const char* reason = nullptr;
    const shader::ShaderBindingLayout* stages[] = {shaders.BindingLayout(pass.Value().entry)};
    auto slotMap = SharedConstantSlotMap::Build(slots, stages, &reason);
    if (!slotMap) {
        Log::Error(LogRenderer, "Virtual shadow mask shared constant map failed: {Reason}",
                   reason != nullptr ? reason : "no reason");
        return Result<void>::Failure(slotMap.Error());
    }

    out.directional = Move(pass.Value());
    out.directionalSlots = slotMap.Value();
    return Result<void>::Success();
}

Result<VirtualShadowMaskTargets>
AddVirtualShadowMaskPasses(RenderGraph& graph, PipelineCache& cache, ShaderSet& shaders,
                           const VirtualShadowMaskShaders& opened,
                           const VirtualShadowMaskInputs& inputs) noexcept {
    using Out = Result<VirtualShadowMaskTargets>;
    if (!opened.IsOpen() || !virtual_shadow_mask_gpu::HasInputs(inputs)) {
        return Out::Failure(ErrorCode::InvalidArgument);
    }

    auto directional =
        virtual_shadow_mask_gpu::AddDirectional(graph, cache, shaders, opened, inputs);
    if (!directional) {
        return Out::Failure(directional.Error());
    }

    VirtualShadowMaskTargets targets;
    targets.directional = directional.Value();
    return Out::Success(targets);
}

} // namespace rocks::render
