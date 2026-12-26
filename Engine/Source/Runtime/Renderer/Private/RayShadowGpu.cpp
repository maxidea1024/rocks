#include <Renderer/RayShadowGpu.h>

#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <Renderer/RendererLog.h>
#include <RendererShaders/RaySceneShaderParameters.shaderparams.h>
#include <RendererShaders/RaySceneShaderTypes.h>
#include <Shared/RaySceneLayout.h>

#include "EngineComputeDispatch.h"
#include "PostPassHelpers.h"

namespace rocks::render {

namespace {

TraceScopeName RayShadowPassName("Renderer.RayShadow");

graphics::PipelineBindingNames RayShadowNames() noexcept {
    graphics::PipelineBindingNames names;
    names.bufferViews[0] = RaySceneName;
    names.bufferViews[1] = RayGeometriesName;
    names.bufferViews[2] = RayTrianglesName;
    names.bufferViews[3] = RayShadowLightDataName;
    names.writableTextures[0] = RayShadowMaskOutputName;
    return names;
}

bool HasRayShadowInputs(const RayShadowInputs& inputs) noexcept {
    return !inputs.scene.scene.IsNull() && !inputs.scene.geometries.IsNull() &&
           !inputs.scene.triangles.IsNull() && inputs.bindings != nullptr &&
           !inputs.depth.IsNull() && !inputs.gbufferA.IsNull() && !inputs.gbufferB.IsNull() &&
           !inputs.gbufferD.IsNull() && !inputs.subsurfaceProfileAtlas.IsNull() &&
           !inputs.lightData.IsNull() && inputs.renderSize.x > 0 && inputs.renderSize.y > 0 &&
           !inputs.lights.IsEmpty() && inputs.lights.Size() <= RayShadowMaxLights;
}

} // namespace

RayShadowTraceConstants MakeRayShadowTraceConstants(const RayShadowLight& light, uint32 layer,
                                                    const RayShadowSettings& settings) noexcept {
    const uint32 flags = (light.transmission ? RayShadowTransmission : 0u) |
                         (settings.twoSided ? RayShadowTwoSided : 0u) |
                         (settings.acceptFirstHit ? RayShadowAcceptFirstHit : 0u);
    RayShadowTraceConstants constants{};
    constants.rayShadowControl = shader::ShaderUint4{light.lightIndex, light.samples, layer, flags};
    constants.rayShadowBias =
        shader::ShaderFloat4{settings.normalBias, settings.selfIntersectionDistance,
                             settings.subsurfaceDistance, light.sourceScale};
    constants.rayShadowFade =
        shader::ShaderFloat4{settings.subsurfaceFadeStart, settings.subsurfaceFadeEnd, 0.0f, 0.0f};
    return constants;
}

Result<void> OpenRayShadow(Allocator& allocator, ShaderSet& shaders,
                           const SharedConstantSlotTable& slots, RayShadowShaders& out) noexcept {
    auto trace = post_pass::OpenPass(allocator, shaders, RayShadowTraceComputeType, 0,
                                     shader::ShaderParameterLayoutOf<RayShadowTraceParameters>(),
                                     RayShadowNames());
    if (!trace) {
        return Result<void>::Failure(trace.Error());
    }

    if (!shaders.EntryFeaturesSupported(trace.Value().entry)) {
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    const char* reason = nullptr;
    const shader::ShaderBindingLayout* stages[] = {shaders.BindingLayout(trace.Value().entry)};
    auto slotMap = SharedConstantSlotMap::Build(slots, stages, &reason);
    if (!slotMap) {
        Log::Error(LogRenderer, "Renderer ray shadow shared constant map failed: {Reason}",
                   reason != nullptr ? reason : "no reason");
        return Result<void>::Failure(slotMap.Error());
    }

    out.trace = Move(trace.Value());
    out.traceSlots = slotMap.Value();
    return Result<void>::Success();
}

Result<GraphTexture> AddRayShadowPasses(RenderGraph& graph, PipelineCache& cache,
                                        ShaderSet& shaders, const RayShadowShaders& opened,
                                        const RayShadowInputs& inputs) noexcept {
    using Out = Result<GraphTexture>;
    if (!opened.IsOpen() || !HasRayShadowInputs(inputs)) {
        return Out::Failure(ErrorCode::InvalidArgument);
    }

    graphics::TextureDesc desc;
    desc.dimension = graphics::TextureDimension::Texture2DArray;
    desc.width = static_cast<uint32>(inputs.renderSize.x);
    desc.height = static_cast<uint32>(inputs.renderSize.y);
    desc.arraySize = static_cast<uint32>(inputs.lights.Size());
    desc.format = RayShadowMaskFormat;
    desc.usage = graphics::TextureUsage::Storage;
    auto mask = graph.CreateTexture(desc, "RayShadowMask");
    if (!mask) {
        return mask;
    }

    auto write = post_pass::CreateMipView(graph, mask.Value(), 0, graphics::ViewAccess::ReadWrite);
    auto* parameters = graph.AllocateParameters<RayShadowTraceParameters>();
    if (!write || parameters == nullptr) {
        return Out::Failure(!write ? write.Error() : ErrorCode::OutOfMemory);
    }

    parameters->rayScene.view = inputs.scene.scene;
    parameters->rayGeometries.view = inputs.scene.geometries;
    parameters->rayTriangles.view = inputs.scene.triangles;
    parameters->rayShadowLightData.view = inputs.lightData;
    parameters->sceneDepth.texture = inputs.depth;
    parameters->gbufferA.texture = inputs.gbufferA;
    parameters->gbufferB.texture = inputs.gbufferB;
    parameters->gbufferD.texture = inputs.gbufferD;
    parameters->subsurfaceProfileAtlas.texture = inputs.subsurfaceProfileAtlas;
    parameters->rayShadowMaskOutput.view = write.Value();
    for (usize layer = 0; layer < inputs.lights.Size(); ++layer) {
        const RayShadowTraceConstants constants = MakeRayShadowTraceConstants(
            inputs.lights[layer], static_cast<uint32>(layer), inputs.settings);
        if (auto traced = engine_compute::AddSharedDispatch(
                graph, cache, shaders, opened.trace.entry, *opened.trace.map, RayShadowNames(),
                parameters, constants, *inputs.bindings, opened.traceSlots,
                post_pass::GroupsOf(inputs.renderSize), RayShadowPassName);
            !traced) {
            return Out::Failure(traced.Error());
        }
    }

    return mask;
}

Result<GraphTexture> CreateRayShadowMaskEmpty(RenderGraph& graph) noexcept {
    return post_pass::AddEmptyTexture(graph, 1, RayShadowMaskFormat, "RayShadowMaskEmpty",
                                      graphics::TextureDimension::Texture2DArray);
}

} // namespace rocks::render
