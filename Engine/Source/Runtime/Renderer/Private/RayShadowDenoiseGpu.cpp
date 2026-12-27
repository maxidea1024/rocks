#include "RayShadowPasses.h"

#include <Renderer/RayShadowHistory.h>
#include <RendererShaders/RaySceneShaderParameters.shaderparams.h>
#include <RendererShaders/RaySceneShaderTypes.h>

#include "EngineComputeDispatch.h"
#include "RayShadowDenoiseSteps.h"

namespace rocks::render {

namespace {

TraceScopeName RayShadowDenoiseName("Renderer.RayShadowDenoise");

struct RayShadowDenoiseLayer {
    // 마스크의 층이다. 신호의 층은 배열의 자리다.
    uint32 maskLayer = 0;
    // 지난 신호의 층이다.
    uint32 previousLayer = NoRayShadowHistoryLayer;
};

// 단계들이 함께 쓰는 것이다.
struct RayShadowDenoiser {
    RenderGraph& graph;
    PipelineCache& cache;
    ShaderSet& shaders;
    const RayShadowShaders& opened;
    const RayShadowInputs& inputs;
    RayShadowDenoiseLayer layers[RayShadowMaxLights];
    uint32 layerCount = 0;
    GraphTexture surface;

    const RayShadowLight& LightOf(uint32 layer) const noexcept {
        return inputs.lights[layers[layer].maskLayer];
    }

    template <typename Parameters>
    Result<void> Dispatch(const RayShadowStage& stage, const char* output,
                          const Parameters* parameters,
                          const RayShadowDenoiseConstants& constants) noexcept {
        return engine_compute::AddSharedDispatch(
            graph, cache, shaders, stage.pass.entry, *stage.pass.map, RayShadowStageNames(output),
            parameters, constants, *inputs.bindings, stage.slots,
            post_pass::GroupsOf(inputs.renderSize), RayShadowDenoiseName);
    }

    Result<post_pass::PassTarget> CreateSignal(const char* name) noexcept {
        return CreateRayShadowLayers(graph, inputs.renderSize, layerCount, RayShadowSignalFormat,
                                     name);
    }

    Result<void> GatherSurface() noexcept;
    Result<GraphTexture> Prepare(GraphTexture traced, GraphTexture distance) noexcept;
    Result<GraphTexture> Filter(GraphTexture signal, const RayShadowFilterStep& step,
                                const char* name) noexcept;
    Result<GraphTexture> Accumulate(GraphTexture signal) noexcept;
    Result<GraphTexture> Resolve(GraphTexture traced, GraphTexture signal) noexcept;
};

Result<void> RayShadowDenoiser::GatherSurface() noexcept {
    auto target = post_pass::CreateTarget(graph, true, inputs.renderSize, RayShadowSurfaceFormat,
                                          "RayShadowSurface");
    auto* parameters = graph.AllocateParameters<RayShadowSurfaceParameters>();
    if (!target || parameters == nullptr) {
        return Result<void>::Failure(!target ? target.Error() : ErrorCode::OutOfMemory);
    }

    surface = target.Value().texture;
    parameters->rayShadowLightData.view = inputs.lightData;
    parameters->sceneDepth.texture = inputs.depth;
    parameters->gbufferA.texture = inputs.gbufferA;
    parameters->gbufferB.texture = inputs.gbufferB;
    parameters->rayShadowSurfaceOutput.view = target.Value().write;
    const RayShadowStage& stage = opened.surface;
    return engine_compute::AddSharedDispatch(
        graph, cache, shaders, stage.pass.entry, *stage.pass.map,
        RayShadowStageNames(RayShadowSurfaceOutputName), parameters, engine_compute::NoConstants{},
        *inputs.bindings, stage.slots, post_pass::GroupsOf(inputs.renderSize),
        RayShadowDenoiseName);
}

Result<GraphTexture> RayShadowDenoiser::Prepare(GraphTexture traced,
                                                GraphTexture distance) noexcept {
    using Out = Result<GraphTexture>;
    auto target = CreateSignal("RayShadowSignal");
    auto* parameters = graph.AllocateParameters<RayShadowPrepareParameters>();
    if (!target || parameters == nullptr) {
        return Out::Failure(!target ? target.Error() : ErrorCode::OutOfMemory);
    }

    parameters->rayShadowLightData.view = inputs.lightData;
    parameters->rayShadowSurface.texture = surface;
    parameters->rayShadowMask.texture = traced;
    parameters->rayShadowDistance.texture = distance;
    parameters->rayShadowSignalOutput.view = target.Value().write;
    for (uint32 layer = 0; layer < layerCount; ++layer) {
        const RayShadowDenoiseConstants constants = MakeRayShadowDenoiseConstants(
            LightOf(layer), layers[layer].maskLayer, layer, RayShadowFilterStep{});
        if (auto added = Dispatch(opened.prepare, RayShadowSignalOutputName, parameters, constants);
            !added) {
            return Out::Failure(added.Error());
        }
    }

    return Out::Success(target.Value().texture);
}

Result<GraphTexture> RayShadowDenoiser::Filter(GraphTexture signal, const RayShadowFilterStep& step,
                                               const char* name) noexcept {
    using Out = Result<GraphTexture>;
    auto target = CreateSignal(name);
    auto* parameters = graph.AllocateParameters<RayShadowFilterParameters>();
    if (!target || parameters == nullptr) {
        return Out::Failure(!target ? target.Error() : ErrorCode::OutOfMemory);
    }

    parameters->rayShadowLightData.view = inputs.lightData;
    parameters->rayShadowSurface.texture = surface;
    parameters->rayShadowSignal.texture = signal;
    parameters->rayShadowSignalOutput.view = target.Value().write;
    for (uint32 layer = 0; layer < layerCount; ++layer) {
        const RayShadowDenoiseConstants constants =
            MakeRayShadowDenoiseConstants(LightOf(layer), layer, layer, step);
        if (auto added = Dispatch(opened.filter, RayShadowSignalOutputName, parameters, constants);
            !added) {
            return Out::Failure(added.Error());
        }
    }

    return Out::Success(target.Value().texture);
}

Result<GraphTexture> RayShadowDenoiser::Accumulate(GraphTexture signal) noexcept {
    using Out = Result<GraphTexture>;
    // 이어지는 광원이 하나도 없으면 지난 텍스처를 묶지 않는다.
    bool continues = false;
    for (uint32 layer = 0; layer < layerCount; ++layer) {
        continues = continues || layers[layer].previousLayer != NoRayShadowHistoryLayer;
    }

    auto previousSurface = continues ? Out::Success(inputs.historySurface)
                                     : post_pass::AddEmptyTexture(graph, 1, RayShadowSurfaceFormat,
                                                                  "RayShadowPreviousSurfaceEmpty");
    auto previousSignal =
        continues ? Out::Success(inputs.historySignal)
                  : post_pass::AddEmptyTexture(graph, 1, RayShadowSignalFormat,
                                               "RayShadowPreviousSignalEmpty",
                                               graphics::TextureDimension::Texture2DArray);
    auto target = CreateSignal("RayShadowHistory");
    auto* parameters = graph.AllocateParameters<RayShadowTemporalParameters>();
    if (!previousSurface || !previousSignal || !target || parameters == nullptr) {
        return Out::Failure(!previousSurface  ? previousSurface.Error()
                            : !previousSignal ? previousSignal.Error()
                            : !target         ? target.Error()
                                              : ErrorCode::OutOfMemory);
    }

    const bool hasVelocity = !inputs.velocity.IsNull();
    parameters->rayShadowLightData.view = inputs.lightData;
    parameters->sceneVelocity.texture = hasVelocity ? inputs.velocity : inputs.gbufferA;
    parameters->rayShadowSurface.texture = surface;
    parameters->rayShadowSignal.texture = signal;
    parameters->rayShadowPreviousSurface.texture = previousSurface.Value();
    parameters->rayShadowPreviousSignal.texture = previousSignal.Value();
    parameters->rayShadowSignalOutput.view = target.Value().write;
    for (uint32 layer = 0; layer < layerCount; ++layer) {
        RayShadowFilterStep step;
        step.flags = RayShadowTemporalFlags(layers[layer].previousLayer, hasVelocity);
        const RayShadowDenoiseConstants constants =
            MakeRayShadowDenoiseConstants(LightOf(layer), layer, layer, step);
        if (auto added =
                Dispatch(opened.temporal, RayShadowSignalOutputName, parameters, constants);
            !added) {
            return Out::Failure(added.Error());
        }
    }

    return Out::Success(target.Value().texture);
}

Result<GraphTexture> RayShadowDenoiser::Resolve(GraphTexture traced, GraphTexture signal) noexcept {
    using Out = Result<GraphTexture>;
    const uint32 maskLayers = static_cast<uint32>(inputs.lights.Size());
    auto target = CreateRayShadowLayers(graph, inputs.renderSize, maskLayers, RayShadowMaskFormat,
                                        "RayShadowMaskDenoised");
    auto* parameters = graph.AllocateParameters<RayShadowResolveParameters>();
    if (!target || parameters == nullptr) {
        return Out::Failure(!target ? target.Error() : ErrorCode::OutOfMemory);
    }

    parameters->rayShadowMask.texture = traced;
    parameters->rayShadowSignal.texture = signal;
    parameters->rayShadowMaskOutput.view = target.Value().write;
    uint32 signalLayer = 0;
    for (uint32 layer = 0; layer < maskLayers; ++layer) {
        const RayShadowLight& light = inputs.lights[layer];
        RayShadowFilterStep step;
        step.flags = RayShadowResolveFlags(light, inputs.settings.denoiser);
        const RayShadowDenoiseConstants constants =
            MakeRayShadowDenoiseConstants(light, light.denoise ? signalLayer++ : 0u, layer, step);
        if (auto added = Dispatch(opened.resolve, RayShadowMaskOutputName, parameters, constants);
            !added) {
            return Out::Failure(added.Error());
        }
    }

    return Out::Success(target.Value().texture);
}

} // namespace

Result<RayShadowTargets>
AddRayShadowDenoisePasses(RenderGraph& graph, PipelineCache& cache, ShaderSet& shaders,
                          const RayShadowShaders& opened, const RayShadowInputs& inputs,
                          GraphTexture traced, GraphTexture distance) noexcept {
    using Out = Result<RayShadowTargets>;
    RayShadowTargets targets;
    targets.mask = traced;
    const RayShadowDenoiserSettings& settings = inputs.settings.denoiser;
    RayShadowDenoiser denoiser{graph, cache, shaders, opened, inputs, {}, 0, {}};
    const bool hasHistory = inputs.history != nullptr && !inputs.historySurface.IsNull() &&
                            !inputs.historySignal.IsNull();
    for (usize layer = 0; layer < inputs.lights.Size(); ++layer) {
        const RayShadowLight& light = inputs.lights[layer];
        if (settings.enabled && light.denoise) {
            denoiser.layers[denoiser.layerCount++] = RayShadowDenoiseLayer{
                static_cast<uint32>(layer),
                hasHistory ? inputs.history->LayerOf(light) : NoRayShadowHistoryLayer};
        }
    }

    if (denoiser.layerCount == 0) {
        return Out::Success(targets);
    }

    if (auto gathered = denoiser.GatherSurface(); !gathered) {
        return Out::Failure(gathered.Error());
    }

    auto signal = denoiser.Prepare(traced, distance);
    if (signal) {
        signal = denoiser.Filter(signal.Value(), RayShadowReconstructionStep(settings),
                                 "RayShadowReconstructed");
    }

    for (uint32 pass = 0; signal && pass < settings.prefilterPasses; ++pass) {
        signal =
            denoiser.Filter(signal.Value(), RayShadowPrefilterStep(pass), "RayShadowPrefiltered");
    }

    if (signal && settings.temporal) {
        signal = denoiser.Accumulate(signal.Value());
        if (signal) {
            targets.surface = denoiser.surface;
            targets.signal = signal.Value();
        }
    }

    if (signal && settings.historySamples > 1) {
        signal = denoiser.Filter(signal.Value(), RayShadowHistoryStep(settings),
                                 "RayShadowHistoryFiltered");
    }

    if (!signal) {
        return Out::Failure(signal.Error());
    }

    auto mask = denoiser.Resolve(traced, signal.Value());
    if (!mask) {
        return Out::Failure(mask.Error());
    }

    targets.mask = mask.Value();
    return Out::Success(targets);
}

} // namespace rocks::render
