#include <Renderer/PostDepthOfFieldGather.h>

#include "ComputeParametersPass.h"
#include "PostDepthOfFieldPass.h"

#include <RendererShaders/DepthOfFieldShaderParameters.h>
#include <RendererShaders/DepthOfFieldShaderParameters.shaderparams.h>

// DOF 조리개 모양 LUT·gather·postfilter pass(Docs/Design/Renderer 51.5.7절 PP2b)다.
namespace rocks::render {

namespace {

TraceScopeName DepthOfFieldBokehLutPassName("Renderer.DepthOfFieldBokehLut");
TraceScopeName DepthOfFieldGatherPassName("Renderer.DepthOfFieldGather");
TraceScopeName DepthOfFieldPostfilterPassName("Renderer.DepthOfFieldPostfilter");

// postfilter가 타일을 건너뛸지 볼 층 번호다(DepthOfFieldTileGather.rsh DepthOfFieldLayer*).
constexpr int32 ForegroundLayerIndex = 0;
constexpr int32 BackgroundLayerIndex = 3;

graphics::PipelineBindingNames BokehLutBindingNames() noexcept {
    graphics::PipelineBindingNames names;
    names.writableTextures[0] = "dofBokehLutTarget";
    return names;
}

graphics::PipelineBindingNames GatherBindingNames() noexcept {
    graphics::PipelineBindingNames names;
    names.writableTextures[0] = "dofGatherTarget";
    names.writableTextures[1] = "dofGatherAlphaTarget";
    names.writableTextures[2] = "dofGatherOcclusionTarget";
    return names;
}

graphics::PipelineBindingNames PostfilterBindingNames() noexcept {
    graphics::PipelineBindingNames names;
    names.writableTextures[0] = "dofPostfilterTarget";
    names.writableTextures[1] = "dofPostfilterAlphaTarget";
    return names;
}

Result<GraphTexture> AddBokehLutPass(RenderGraph& graph, PipelineCache& cache, ShaderSet& shaders,
                                     const DepthOfFieldShaders& opened,
                                     const DepthOfFieldBokehModel& bokeh,
                                     DepthOfFieldBokehLutFormat format, const char* name) noexcept {
    using ResultType = Result<GraphTexture>;
    constexpr int32 Side = static_cast<int32>(DepthOfFieldBokehLutSize);
    const IntVec2 size(Side, Side);
    auto target = depth_of_field::CreateTarget(graph, true, size, DepthOfFieldColorFormat, name);
    auto* parameters = graph.AllocateParameters<DepthOfFieldBokehLutParameters>();
    if (!target || parameters == nullptr) {
        return ResultType::Failure(!target ? target.Error() : ErrorCode::OutOfMemory);
    }

    parameters->dofBokehLutTarget.view = target.Value().write;
    DepthOfFieldBokehLutConstants constants{};
    constants.lutOptions = {static_cast<int32>(format), static_cast<int32>(bokeh.shape),
                            bokeh.bladeCount, 0};
    constants.lutShape = {bokeh.rotation, bokeh.radiusToCircumscribed, bokeh.radiusToIncircle,
                          bokeh.squeeze};
    constants.lutBlade = {bokeh.bladeRadius, bokeh.bladeCenterOffset, 0.0f, 0.0f};
    if (auto added = AddComputeParametersPass(
            graph, cache, shaders, opened.bokehLut.entry, *opened.bokehLut.map,
            BokehLutBindingNames(), parameters, &constants, depth_of_field::GroupsOf(size),
            DepthOfFieldBokehLutPassName, "depth of field bokeh LUT");
        !added) {
        return ResultType::Failure(added.Error());
    }

    return ResultType::Success(target.Value().texture);
}

struct GatherOutput {
    DepthOfFieldLayer layer;
    GraphTexture occlusion;
};

Result<GatherOutput> AddGatherPass(RenderGraph& graph, PipelineCache& cache, ShaderSet& shaders,
                                   const DepthOfFieldShaders& opened,
                                   const DepthOfFieldGatherInputs& inputs,
                                   DepthOfFieldGatherKind kind, GraphTexture bokehLut,
                                   const char* name) noexcept {
    using ResultType = Result<GatherOutput>;
    const DepthOfFieldPlan& plan = *inputs.plan;
    // 약한 흐림은 색의 알파 대신 불투명도를 쓰므로 층 알파가 따로 없다.
    const bool separateAlpha = plan.alpha && kind != DepthOfFieldGatherKind::SlightOutOfFocus;
    const bool writesOcclusion = kind == DepthOfFieldGatherKind::Background ||
                                 kind == DepthOfFieldGatherKind::BackgroundCinematic;
    const bool scattered =
        writesOcclusion || kind == DepthOfFieldGatherKind::BackgroundLow
            ? plan.scatterBackground
            : plan.scatterForeground && kind <= DepthOfFieldGatherKind::Foreground;
    auto color =
        depth_of_field::CreateTarget(graph, true, plan.gatherSize, DepthOfFieldColorFormat, name,
                                     scattered && plan.postfilter == DepthOfFieldPostfilter::None);
    auto alpha = depth_of_field::CreateTarget(graph, separateAlpha, plan.gatherSize,
                                              DepthOfFieldColorFormat, "DepthOfFieldGatherAlpha");
    auto occlusion =
        depth_of_field::CreateTarget(graph, writesOcclusion, plan.gatherSize,
                                     DepthOfFieldColorFormat, "DepthOfFieldGatherOcclusion");
    auto* parameters = graph.AllocateParameters<DepthOfFieldGatherParameters>();
    if (!color || !alpha || !occlusion || parameters == nullptr) {
        return ResultType::Failure(!color       ? color.Error()
                                   : !alpha     ? alpha.Error()
                                   : !occlusion ? occlusion.Error()
                                                : ErrorCode::OutOfMemory);
    }

    parameters->dofGatherColor.texture = inputs.reduced.color;
    parameters->dofGatherColor.sampler =
        depth_of_field::BilinearSampler(graphics::AddressMode::Clamp);
    parameters->dofGatherCoc.texture = inputs.reduced.coc;
    parameters->dofGatherTileForeground.texture = inputs.tiles.foreground;
    parameters->dofGatherTileBackground.texture = inputs.tiles.background;
    parameters->dofGatherBokehLut.texture = bokehLut;
    parameters->dofGatherBokehLut.sampler =
        depth_of_field::BilinearSampler(graphics::AddressMode::Wrap);
    parameters->dofGatherTarget.view = color.Value().write;
    parameters->dofGatherAlphaTarget.view = alpha.Value().write;
    parameters->dofGatherOcclusionTarget.view = occlusion.Value().write;
    const IntVec2 reduced = plan.ReducedSize();
    const float reducedWidth = static_cast<float>(reduced.x);
    const float reducedHeight = static_cast<float>(reduced.y);
    const float squeeze = inputs.bokeh->squeeze;
    DepthOfFieldGatherConstants constants{};
    constants.gatherSizes = {plan.preprocessSize.x, plan.preprocessSize.y, plan.gatherSize.x,
                             plan.gatherSize.y};
    constants.gatherKernel = {static_cast<float>(plan.ringCount), static_cast<float>(plan.mipCount),
                              squeeze, 1.0f / squeeze};
    constants.gatherReduced = {reducedWidth, reducedHeight, 1.0f / reducedWidth,
                               1.0f / reducedHeight};
    const DepthOfFieldPetzvalModel& petzval = plan.petzval;
    constants.gatherPetzval = {petzval.strength, petzval.falloff, petzval.boxExtents[0],
                               petzval.boxExtents[1]};
    constants.gatherPetzvalBox = {petzval.boxRadius, 0.0f, 0.0f, 0.0f};
    const DepthOfFieldShaders::Pass& pass =
        opened.gather[DepthOfFieldGatherPermutation(kind, !bokehLut.IsNull(), plan.alpha)];
    if (auto added = AddComputeParametersPass(graph, cache, shaders, pass.entry, *pass.map,
                                              GatherBindingNames(), parameters, &constants,
                                              depth_of_field::GroupsOf(plan.gatherSize),
                                              DepthOfFieldGatherPassName, name);
        !added) {
        return ResultType::Failure(added.Error());
    }

    GatherOutput output;
    output.layer.color = color.Value().texture;
    output.layer.alpha = alpha.Value().texture;
    output.occlusion = occlusion.Value().texture;
    return ResultType::Success(output);
}

// 계획이 잡음을 지우지 않으면 source 그대로다.
Result<DepthOfFieldLayer> AddPostfilterPass(RenderGraph& graph, PipelineCache& cache,
                                            ShaderSet& shaders, const DepthOfFieldShaders& opened,
                                            const DepthOfFieldGatherInputs& inputs,
                                            int32 layerIndex, const DepthOfFieldLayer& source,
                                            const char* name) noexcept {
    using ResultType = Result<DepthOfFieldLayer>;
    const DepthOfFieldPlan& plan = *inputs.plan;
    if (plan.postfilter == DepthOfFieldPostfilter::None) {
        return ResultType::Success(source);
    }

    const bool scattered =
        layerIndex == ForegroundLayerIndex ? plan.scatterForeground : plan.scatterBackground;
    auto color = depth_of_field::CreateTarget(graph, true, plan.gatherSize, DepthOfFieldColorFormat,
                                              name, scattered);
    auto alpha = depth_of_field::CreateTarget(
        graph, plan.alpha, plan.gatherSize, DepthOfFieldColorFormat, "DepthOfFieldPostfilterAlpha");
    auto* parameters = graph.AllocateParameters<DepthOfFieldPostfilterParameters>();
    if (!color || !alpha || parameters == nullptr) {
        return ResultType::Failure(!color   ? color.Error()
                                   : !alpha ? alpha.Error()
                                            : ErrorCode::OutOfMemory);
    }

    parameters->dofPostfilterColor.texture = source.color;
    parameters->dofPostfilterAlpha.texture = source.alpha;
    parameters->dofPostfilterTileForeground.texture = inputs.tiles.foreground;
    parameters->dofPostfilterTileBackground.texture = inputs.tiles.background;
    parameters->dofPostfilterTarget.view = color.Value().write;
    parameters->dofPostfilterAlphaTarget.view = alpha.Value().write;
    DepthOfFieldPostfilterConstants constants{};
    constants.postfilterOptions = {plan.gatherSize.x, plan.gatherSize.y, layerIndex, 0};
    const DepthOfFieldShaders::Pass& pass = opened.postfilter[DepthOfFieldPostfilterPermutation(
        plan.postfilter == DepthOfFieldPostfilter::Maximum, plan.alpha)];
    if (auto added = AddComputeParametersPass(graph, cache, shaders, pass.entry, *pass.map,
                                              PostfilterBindingNames(), parameters, &constants,
                                              depth_of_field::GroupsOf(plan.gatherSize),
                                              DepthOfFieldPostfilterPassName, name);
        !added) {
        return ResultType::Failure(added.Error());
    }

    DepthOfFieldLayer layer;
    layer.color = color.Value().texture;
    layer.alpha = alpha.Value().texture;
    return ResultType::Success(layer);
}

} // namespace

namespace depth_of_field {

Result<void> OpenGather(Allocator& allocator, ShaderSet& shaders,
                        DepthOfFieldShaders& out) noexcept {
    auto lut = depth_of_field::OpenPass(
        allocator, shaders, DepthOfFieldBokehLutComputeType, 0,
        shader::ShaderParameterLayoutOf<DepthOfFieldBokehLutParameters>(), BokehLutBindingNames());
    if (!lut) {
        return Result<void>::Failure(lut.Error());
    }

    out.bokehLut = Move(lut.Value());
    for (uint32 permutation = 0; permutation < DepthOfFieldGatherPermutationCount; ++permutation) {
        if (!DepthOfFieldGatherPermutationCompiled(permutation)) {
            continue;
        }

        auto gather = depth_of_field::OpenPass(
            allocator, shaders, DepthOfFieldGatherComputeType, permutation,
            shader::ShaderParameterLayoutOf<DepthOfFieldGatherParameters>(), GatherBindingNames());
        if (!gather) {
            return Result<void>::Failure(gather.Error());
        }

        out.gather[permutation] = Move(gather.Value());
    }

    return depth_of_field::OpenPasses(
        allocator, shaders, DepthOfFieldPostfilterComputeType,
        shader::ShaderParameterLayoutOf<DepthOfFieldPostfilterParameters>(),
        PostfilterBindingNames(), out.postfilter);
}

} // namespace depth_of_field

Result<DepthOfFieldBokehLuts>
AddDepthOfFieldBokehLutPasses(RenderGraph& graph, PipelineCache& cache, ShaderSet& shaders,
                              const DepthOfFieldShaders& opened, const DepthOfFieldPlan& plan,
                              const DepthOfFieldBokehModel& bokeh) noexcept {
    using ResultType = Result<DepthOfFieldBokehLuts>;
    if (!opened.IsOpen() || !plan.enabled) {
        return ResultType::Failure(ErrorCode::InvalidArgument);
    }

    DepthOfFieldBokehLuts luts;
    if (bokeh.shape == DepthOfFieldBokehShape::Circle) {
        return ResultType::Success(luts);
    }

    struct Request {
        bool wanted;
        DepthOfFieldBokehLutFormat format;
        const char* name;
        GraphTexture* target;
    };

    const Request requests[] = {{plan.scatterBokeh || plan.recombineBokeh,
                                 DepthOfFieldBokehLutFormat::EdgeFactor,
                                 "DepthOfFieldBokehEdgeFactor", &luts.edgeFactor},
                                {plan.recombineBokeh, DepthOfFieldBokehLutFormat::PixelToCoc,
                                 "DepthOfFieldBokehPixelToCoc", &luts.pixelToCoc},
                                {plan.gatherBokeh, DepthOfFieldBokehLutFormat::GatherOffset,
                                 "DepthOfFieldBokehGatherOffset", &luts.gatherOffset}};
    for (const Request& request : requests) {
        if (!request.wanted) {
            continue;
        }

        auto lut =
            AddBokehLutPass(graph, cache, shaders, opened, bokeh, request.format, request.name);
        if (!lut) {
            return ResultType::Failure(lut.Error());
        }

        *request.target = lut.Value();
    }

    return ResultType::Success(luts);
}

Result<DepthOfFieldGatherLayers>
AddDepthOfFieldGatherPasses(RenderGraph& graph, PipelineCache& cache, ShaderSet& shaders,
                            const DepthOfFieldShaders& opened,
                            const DepthOfFieldGatherInputs& inputs) noexcept {
    using ResultType = Result<DepthOfFieldGatherLayers>;
    if (!opened.IsOpen() || inputs.plan == nullptr || inputs.bokeh == nullptr ||
        !inputs.plan->enabled || inputs.reduced.color.IsNull() ||
        inputs.reduced.coc.IsNull() == inputs.plan->alpha || inputs.tiles.foreground.IsNull() ||
        inputs.tiles.background.IsNull() || !(inputs.bokeh->squeeze > 0.0f)) {
        return ResultType::Failure(ErrorCode::InvalidArgument);
    }

    const DepthOfFieldPlan& plan = *inputs.plan;
    // 약한 흐림의 조리개 모양은 흩뿌리기와 LUT를 같이 쓰지만 따로 끌 수 있다.
    const GraphTexture slightLut = plan.recombineBokeh ? inputs.luts.edgeFactor : GraphTexture{};
    DepthOfFieldGatherLayers layers;
    if (plan.gatherForeground) {
        auto gathered = AddGatherPass(graph, cache, shaders, opened, inputs, plan.foregroundKind,
                                      inputs.luts.gatherOffset, "DepthOfFieldGatherForeground");
        if (!gathered) {
            return ResultType::Failure(gathered.Error());
        }

        auto filtered =
            AddPostfilterPass(graph, cache, shaders, opened, inputs, ForegroundLayerIndex,
                              gathered.Value().layer, "DepthOfFieldPostfilterForeground");
        if (!filtered) {
            return ResultType::Failure(filtered.Error());
        }

        layers.foreground = filtered.Value();
    }

    if (plan.gatherHoleFilling) {
        auto gathered = AddGatherPass(graph, cache, shaders, opened, inputs,
                                      DepthOfFieldGatherKind::ForegroundHoleFilling, GraphTexture{},
                                      "DepthOfFieldGatherHoleFilling");
        if (!gathered) {
            return ResultType::Failure(gathered.Error());
        }

        layers.holeFilling = gathered.Value().layer;
    }

    if (plan.gatherSlightOutOfFocus) {
        auto gathered = AddGatherPass(graph, cache, shaders, opened, inputs,
                                      DepthOfFieldGatherKind::SlightOutOfFocus, slightLut,
                                      "DepthOfFieldGatherSlightOutOfFocus");
        if (!gathered) {
            return ResultType::Failure(gathered.Error());
        }

        layers.slightOutOfFocus = gathered.Value().layer;
    }

    if (plan.gatherBackground) {
        auto gathered = AddGatherPass(graph, cache, shaders, opened, inputs, plan.backgroundKind,
                                      inputs.luts.gatherOffset, "DepthOfFieldGatherBackground");
        if (!gathered) {
            return ResultType::Failure(gathered.Error());
        }

        auto filtered =
            AddPostfilterPass(graph, cache, shaders, opened, inputs, BackgroundLayerIndex,
                              gathered.Value().layer, "DepthOfFieldPostfilterBackground");
        if (!filtered) {
            return ResultType::Failure(filtered.Error());
        }

        layers.background = filtered.Value();
        layers.backgroundOcclusion = gathered.Value().occlusion;
    }

    return ResultType::Success(layers);
}

} // namespace rocks::render
