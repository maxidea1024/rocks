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
TraceScopeName LocalPassName("Renderer.VirtualShadowLocalMask");

graphics::PipelineBindingNames DirectionalNames() noexcept {
    graphics::PipelineBindingNames names;
    names.bufferViews[0] = VirtualShadowMapsName;
    names.bufferViews[1] = VirtualShadowLightDataName;
    names.writableTextures[0] = VirtualShadowDirectionalMaskName;
    return names;
}

graphics::PipelineBindingNames LocalNames() noexcept {
    graphics::PipelineBindingNames names;
    names.bufferViews[0] = VirtualShadowMapsName;
    names.bufferViews[1] = VirtualShadowLightDataName;
    names.bufferViews[2] = VirtualShadowLightGridName;
    names.writableTextures[0] = VirtualShadowLocalMaskName;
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
           (!inputs.directionalLights.IsEmpty() || !inputs.lightGrid.IsNull()) &&
           IsInRange(inputs.directional) && IsInRange(inputs.local);
}

VirtualShadowMaskConstants MakeConstants(const VirtualShadowMaskInputs& inputs,
                                         const VirtualShadowRayCounts& counts,
                                         const VirtualShadowMaskLight& light,
                                         uint32 layer) noexcept {
    VirtualShadowMaskConstants constants{};
    constants.virtualShadowMaskRun = shader::ShaderUint4{light.light, layer, inputs.noiseFrame, 0};
    constants.virtualShadowMaskRays = shader::ShaderUint4{counts.rays, counts.samples, 0, 0};
    constants.virtualShadowMaskScale =
        shader::ShaderFloat4{light.sourceAngleScale, inputs.screenRayLength, 0.0f, 0.0f};
    return constants;
}

// 폭이 1인 0 텍스처다.
Result<GraphTexture> CreateEmptyMask(RenderGraph& graph, graphics::TextureDimension dimension,
                                     graphics::PixelFormat format, Span<const uint8> zero,
                                     const char* name) noexcept {
    graphics::TextureDesc desc;
    desc.width = 1;
    desc.height = 1;
    desc.dimension = dimension;
    desc.format = format;
    desc.usage = graphics::TextureUsage::Sampled;
    auto texture = graph.CreateTexture(desc, name);
    if (!texture) {
        return texture;
    }

    if (auto uploaded = graph.UploadTexture(texture.Value(), 0, zero); !uploaded) {
        return Result<GraphTexture>::Failure(uploaded.Error());
    }

    return texture;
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

// 두 CS의 자원 가운데 같은 것을 채운다.
template <typename Parameters>
void SetShared(Parameters& parameters, const VirtualShadowMaskInputs& inputs,
               GraphTexture opacity) noexcept {
    parameters.virtualShadowMaps.view = inputs.reads.pages;
    parameters.virtualShadowPool.texture = inputs.reads.pool;
    parameters.virtualShadowLightData.view = inputs.lightData;
    parameters.sceneDepth.texture = inputs.depth;
    parameters.gbufferA.texture = inputs.gbufferA;
    parameters.gbufferB.texture = inputs.gbufferB;
    parameters.gbufferD.texture = opacity;
    parameters.virtualShadowBlueNoise.texture = inputs.blueNoise;
}

Result<GraphTexture> AddDirectional(RenderGraph& graph, PipelineCache& cache, ShaderSet& shaders,
                                    const VirtualShadowMaskShaders& opened,
                                    const VirtualShadowMaskInputs& inputs,
                                    GraphTexture opacity) noexcept {
    using Out = Result<GraphTexture>;
    const uint32 layers = static_cast<uint32>(inputs.directionalLights.Size());
    auto mask =
        CreateRayShadowLayers(graph, inputs.renderSize, layers, VirtualShadowDirectionalMaskFormat,
                              "VirtualShadowDirectionalMask");
    if (!mask) {
        return Out::Failure(mask.Error());
    }

    auto* parameters = graph.AllocateParameters<VirtualShadowDirectionalMaskParameters>();
    if (parameters == nullptr) {
        return Out::Failure(ErrorCode::OutOfMemory);
    }

    SetShared(*parameters, inputs, opacity);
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

Result<GraphTexture> AddLocal(RenderGraph& graph, PipelineCache& cache, ShaderSet& shaders,
                              const VirtualShadowMaskShaders& opened,
                              const VirtualShadowMaskInputs& inputs,
                              GraphTexture opacity) noexcept {
    using Out = Result<GraphTexture>;
    auto mask = post_pass::CreateTarget(graph, true, inputs.renderSize,
                                        VirtualShadowLocalMaskFormat, "VirtualShadowLocalMask");
    if (!mask) {
        return Out::Failure(mask.Error());
    }

    auto* parameters = graph.AllocateParameters<VirtualShadowLocalMaskParameters>();
    if (parameters == nullptr) {
        return Out::Failure(ErrorCode::OutOfMemory);
    }

    SetShared(*parameters, inputs, opacity);
    parameters->virtualShadowLightGrid.view = inputs.lightGrid;
    parameters->virtualShadowLocalMask.view = mask.Value().write;
    // 광원 번호와 층은 읽지 않는다.
    const VirtualShadowMaskConstants constants = MakeConstants(inputs, inputs.local, {}, 0);
    if (auto added = engine_compute::AddSharedDispatch(
            graph, cache, shaders, opened.local.entry, *opened.local.map, LocalNames(), parameters,
            constants, *inputs.bindings, opened.localSlots, post_pass::GroupsOf(inputs.renderSize),
            LocalPassName);
        !added) {
        return Out::Failure(added.Error());
    }

    return Out::Success(mask.Value().texture);
}

// 셰이더 하나와 그 공유 상수의 자리를 연다.
Result<void> OpenOne(Allocator& allocator, ShaderSet& shaders, const SharedConstantSlotTable& slots,
                     const shader::ShaderTypeName& type,
                     const shader::ShaderParameterLayout& layout,
                     const graphics::PipelineBindingNames& names, PostShaderPass& outPass,
                     SharedConstantSlotMap& outSlots) noexcept {
    auto pass = post_pass::OpenPass(allocator, shaders, type, 0, layout, names);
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

    outPass = Move(pass.Value());
    outSlots = slotMap.Value();
    return Result<void>::Success();
}

} // namespace virtual_shadow_mask_gpu

Result<void> FillEmptyVirtualShadowMasks(RenderGraph& graph,
                                         VirtualShadowMaskTargets& targets) noexcept {
    // 두 형식의 texel 가운데 큰 쪽이다(RGBA16Uint).
    constexpr uint8 Zero[8] = {};
    constexpr usize DirectionalTexelBytes = 2;
    if (targets.directional.IsNull()) {
        auto empty = virtual_shadow_mask_gpu::CreateEmptyMask(
            graph, graphics::TextureDimension::Texture2DArray, VirtualShadowDirectionalMaskFormat,
            Span<const uint8>(Zero, DirectionalTexelBytes), "NoVirtualShadowDirectionalMask");
        if (!empty) {
            return Result<void>::Failure(empty.Error());
        }

        targets.directional = empty.Value();
    }

    if (targets.local.IsNull()) {
        auto empty = virtual_shadow_mask_gpu::CreateEmptyMask(
            graph, graphics::TextureDimension::Texture2D, VirtualShadowLocalMaskFormat,
            Span<const uint8>(Zero), "NoVirtualShadowLocalMask");
        if (!empty) {
            return Result<void>::Failure(empty.Error());
        }

        targets.local = empty.Value();
    }

    return Result<void>::Success();
}

Result<void> OpenVirtualShadowMask(Allocator& allocator, ShaderSet& shaders,
                                   const SharedConstantSlotTable& slots,
                                   VirtualShadowMaskShaders& out) noexcept {
    VirtualShadowMaskShaders opened;
    if (auto directional = virtual_shadow_mask_gpu::OpenOne(
            allocator, shaders, slots, VirtualShadowDirectionalMaskComputeType,
            shader::ShaderParameterLayoutOf<VirtualShadowDirectionalMaskParameters>(),
            virtual_shadow_mask_gpu::DirectionalNames(), opened.directional,
            opened.directionalSlots);
        !directional) {
        return directional;
    }

    if (auto local = virtual_shadow_mask_gpu::OpenOne(
            allocator, shaders, slots, VirtualShadowLocalMaskComputeType,
            shader::ShaderParameterLayoutOf<VirtualShadowLocalMaskParameters>(),
            virtual_shadow_mask_gpu::LocalNames(), opened.local, opened.localSlots);
        !local) {
        return local;
    }

    out = Move(opened);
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

    auto opacity = virtual_shadow_mask_gpu::OpacityOf(graph, inputs);
    if (!opacity) {
        return Out::Failure(opacity.Error());
    }

    VirtualShadowMaskTargets targets;
    if (!inputs.directionalLights.IsEmpty()) {
        auto directional = virtual_shadow_mask_gpu::AddDirectional(graph, cache, shaders, opened,
                                                                   inputs, opacity.Value());
        if (!directional) {
            return Out::Failure(directional.Error());
        }

        targets.directional = directional.Value();
    }

    if (!inputs.lightGrid.IsNull()) {
        auto local = virtual_shadow_mask_gpu::AddLocal(graph, cache, shaders, opened, inputs,
                                                       opacity.Value());
        if (!local) {
            return Out::Failure(local.Error());
        }

        targets.local = local.Value();
    }

    return Out::Success(targets);
}

} // namespace rocks::render
