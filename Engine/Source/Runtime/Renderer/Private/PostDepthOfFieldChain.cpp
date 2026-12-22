#include <Renderer/PostDepthOfFieldChain.h>

#include <Renderer/PostDepthOfField.h>
#include <Renderer/PostDepthOfFieldGather.h>
#include <Renderer/PostDepthOfFieldRecombine.h>
#include <Renderer/PostDepthOfFieldScatter.h>

// DOF pass 사슬(Docs/Design/Renderer 51.5.4절 순서)이다.
namespace rocks::render {

Result<DepthOfFieldChainResult>
AddDepthOfFieldPasses(RenderGraph& graph, const graphics::Device& device, PipelineCache& cache,
                      ShaderSet& shaders, const DepthOfFieldShaders& opened,
                      const DepthOfFieldChainInputs& inputs) noexcept {
    using ResultType = Result<DepthOfFieldChainResult>;
    if (!opened.IsOpen() || inputs.view == nullptr || inputs.sceneColor.IsNull() ||
        inputs.sceneDepth.IsNull() || !DepthOfFieldEnabled(*inputs.view)) {
        return ResultType::Failure(ErrorCode::InvalidArgument);
    }

    const RenderView& view = *inputs.view;
    const ViewDepthOfFieldSettings& settings = view.depthOfFieldSettings;
    const DepthOfFieldCocModel model = MakeDepthOfFieldCocModel(view);
    const DepthOfFieldBokehModel bokeh =
        MakeDepthOfFieldBokehModel(view.post.depthOfField, model.fstop);
    const DepthOfFieldPlan plan = PlanDepthOfField(view, model);
    DepthOfFieldChainResult result;
    result.sceneColor = inputs.sceneColor;
    if (!DepthOfFieldRecombines(plan)) {
        return ResultType::Success(result);
    }

    // 입력 준비: 색 + CoC, 이전 프레임과 섞기, CoC 타일이다.
    DepthOfFieldInputs setupInputs;
    setupInputs.sceneColor = inputs.sceneColor;
    setupInputs.sceneDepth = inputs.sceneDepth;
    setupInputs.viewRectMin = view.viewRectMin;
    setupInputs.depthTransform = ComputeInvDeviceZToWorldZTransform(view.viewToClipNoJitter);
    setupInputs.plan = &plan;
    setupInputs.model = &model;
    auto setup = AddDepthOfFieldSetupPass(graph, cache, shaders, opened, setupInputs);
    if (!setup) {
        return ResultType::Failure(setup.Error());
    }

    DepthOfFieldTexture preprocess =
        plan.setupOutput == DepthOfFieldSetupOutput::Full ? setup.Value().full : setup.Value().half;
    if (plan.temporal) {
        DepthOfFieldTemporalInputs temporal;
        temporal.setup = preprocess;
        temporal.sceneDepth = inputs.sceneDepth;
        temporal.velocity = inputs.velocity;
        temporal.viewRectMin = view.viewRectMin;
        temporal.exposure = inputs.exposure;
        temporal.jitter = view.temporalJitter;
        temporal.clipToPrevClip = inputs.clipToPrevClip;
        temporal.preExposure = view.preExposure;
        temporal.frameIndex = view.frameIndex;
        temporal.reset = inputs.reset;
        temporal.history = inputs.history;
        temporal.quality = settings.temporalAAQuality;
        temporal.cocBilateralStrength = settings.temporalAACocBilateralFilterStrength;
        temporal.plan = &plan;
        auto filtered = AddDepthOfFieldTemporalPass(graph, cache, shaders, opened, temporal);
        if (!filtered) {
            return ResultType::Failure(filtered.Error());
        }

        preprocess = filtered.Value();
        result.history = DepthOfFieldHistory{preprocess, plan.preprocessViewSize, plan.divisor,
                                             view.preExposure};
    }

    auto tiles = AddDepthOfFieldTilePasses(graph, cache, shaders, opened, plan, preprocess);
    if (!tiles) {
        return ResultType::Failure(tiles.Error());
    }

    // gather 입력 밉이다. 흩뿌리는 view는 밝은 점을 목록으로 뺀다.
    const bool scatters = plan.scatterForeground || plan.scatterBackground;
    DepthOfFieldTexture reduced;
    DepthOfFieldScatterList list;
    if (scatters) {
        DepthOfFieldScatterSelectInputs select;
        auto neighbors =
            AddDepthOfFieldDownsamplePass(graph, cache, shaders, opened, plan, preprocess);
        if (!neighbors) {
            return ResultType::Failure(neighbors.Error());
        }

        select.plan = &plan;
        select.settings = &settings;
        select.bokeh = &bokeh;
        select.preprocess = preprocess;
        select.neighbors = neighbors.Value();
        select.exposure = inputs.exposure;
        select.preExposure = view.preExposure;
        auto selected =
            AddDepthOfFieldScatterSelectPasses(graph, device, cache, shaders, opened, select);
        if (!selected) {
            return ResultType::Failure(selected.Error());
        }

        reduced = selected.Value().reduced;
        list = selected.Value().list;
    } else {
        auto mips =
            AddDepthOfFieldReducePasses(graph, device, cache, shaders, opened, plan, preprocess);
        if (!mips) {
            return ResultType::Failure(mips.Error());
        }

        reduced = mips.Value();
    }

    auto luts = AddDepthOfFieldBokehLutPasses(graph, cache, shaders, opened, plan, bokeh);
    if (!luts) {
        return ResultType::Failure(luts.Error());
    }

    // 흐린 층을 모으고 밝은 점을 더한다.
    DepthOfFieldGatherInputs gather;
    gather.plan = &plan;
    gather.bokeh = &bokeh;
    gather.reduced = reduced;
    gather.tiles = tiles.Value().dilated;
    gather.luts = luts.Value();
    auto layers = AddDepthOfFieldGatherPasses(graph, cache, shaders, opened, gather);
    if (!layers) {
        return ResultType::Failure(layers.Error());
    }

    if (scatters) {
        DepthOfFieldScatterInputs scatter;
        scatter.plan = &plan;
        scatter.bokeh = &bokeh;
        scatter.luts = luts.Value();
        scatter.list = list;
        scatter.layers = layers.Value();
        if (auto drawn = AddDepthOfFieldScatterPasses(graph, cache, shaders, opened, scatter);
            !drawn) {
            return ResultType::Failure(drawn.Error());
        }
    }

    DepthOfFieldRecombineInputs recombine;
    recombine.sceneColor = inputs.sceneColor;
    recombine.sceneDepth = inputs.sceneDepth;
    recombine.viewRectMin = view.viewRectMin;
    recombine.bufferSize = inputs.bufferSize;
    recombine.depthTransform = setupInputs.depthTransform;
    recombine.setupFull = setup.Value().full.color;
    recombine.jitter = view.temporalJitter;
    recombine.frameIndex = view.frameIndex;
    recombine.historyRejectionBoost = settings.slightOutOfFocusHistoryRejectionBoost;
    recombine.plan = &plan;
    recombine.model = &model;
    recombine.bokeh = &bokeh;
    recombine.luts = luts.Value();
    recombine.layers = layers.Value();
    auto composed = AddDepthOfFieldRecombinePass(graph, cache, shaders, opened, recombine);
    if (!composed) {
        return ResultType::Failure(composed.Error());
    }

    result.sceneColor = composed.Value();
    return ResultType::Success(result);
}

} // namespace rocks::render
