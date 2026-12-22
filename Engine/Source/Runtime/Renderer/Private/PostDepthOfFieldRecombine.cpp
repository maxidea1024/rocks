#include <Renderer/PostDepthOfFieldRecombine.h>

#include "ComputeParametersPass.h"
#include "PostDepthOfFieldPass.h"

#include <Core/Move.h>
#include <RenderGraph/GraphPassAccesses.h>
#include <Renderer/RendererGpu.h>
#include <RendererShaders/DepthOfFieldShaderParameters.shaderparams.h>

// DOF 합치기 pass(Docs/Design/Renderer 51.5.9절 PP2d)다.
namespace rocks::render {

namespace {

using depth_of_field::BilinearSampler;
using depth_of_field::CreateTarget;
using depth_of_field::GroupsOf;
using depth_of_field::OpenPass;

TraceScopeName DepthOfFieldRecombineClearPassName("Renderer.DepthOfFieldRecombineClear");
TraceScopeName DepthOfFieldRecombinePassName("Renderer.DepthOfFieldRecombine");

// 셰이더 난수의 프레임 주기다(UE StateFrameIndexMod8).
constexpr uint32 RecombineNoisePeriod = 8;

graphics::PipelineBindingNames RecombineBindingNames() noexcept {
    graphics::PipelineBindingNames names;
    names.writableTextures[0] = "dofRecombineTarget";
    return names;
}

bool ReadsSetupFull(const DepthOfFieldPlan& plan) noexcept {
    return plan.recombineQuality > 0 && !plan.alpha;
}

// 계획이 요구하는 층이 모두 있는가다.
bool ValidLayer(bool wanted, bool alpha, const DepthOfFieldLayer& layer) noexcept {
    return !wanted || (!layer.color.IsNull() && layer.alpha.IsNull() != alpha);
}

} // namespace

Result<void> depth_of_field::OpenRecombine(Allocator& allocator, ShaderSet& shaders,
                                           DepthOfFieldShaders& out) noexcept {
    for (uint32 permutation = 0; permutation < DepthOfFieldRecombinePermutationCount;
         ++permutation) {
        if (!DepthOfFieldRecombinePermutationCompiled(permutation)) {
            continue;
        }

        auto pass = OpenPass(allocator, shaders, DepthOfFieldRecombineComputeType, permutation,
                             shader::ShaderParameterLayoutOf<DepthOfFieldRecombineParameters>(),
                             RecombineBindingNames());
        if (!pass) {
            return Result<void>::Failure(pass.Error());
        }

        out.recombine[permutation] = Move(pass.Value());
    }

    return Result<void>::Success();
}

DepthOfFieldRecombineConstants
ComputeDepthOfFieldRecombineConstants(const DepthOfFieldRecombineInputs& inputs) noexcept {
    const DepthOfFieldPlan& plan = *inputs.plan;
    const DepthOfFieldCocModel& model = *inputs.model;
    const float divisor = static_cast<float>(plan.divisor);
    const Vec2 full(static_cast<float>(plan.fullSize.x), static_cast<float>(plan.fullSize.y));
    // 층의 texel이 덮는 view는 올림한 크기라 나누어떨어지지 않으면 view보다 조금 넓다.
    const Vec2 covered(static_cast<float>(plan.preprocessViewSize.x) /
                           (divisor * static_cast<float>(plan.preprocessSize.x)),
                       static_cast<float>(plan.preprocessViewSize.y) /
                           (divisor * static_cast<float>(plan.preprocessSize.y)));
    const Vec2 scale(covered.x * static_cast<float>(plan.gatherSize.x) / full.x,
                     covered.y * static_cast<float>(plan.gatherSize.y) / full.y);
    const Vec2 jitter = plan.temporal ? inputs.jitter : Vec2(0.0f, 0.0f);
    const float encodedToGather = plan.EncodedToGather();
    const float basis = plan.gatherBasis;
    DepthOfFieldRecombineConstants constants{};
    constants.recombineRect = {inputs.viewRectMin.x, inputs.viewRectMin.y, plan.fullSize.x,
                               plan.fullSize.y};
    constants.recombineMapping = {scale.x, scale.y, -jitter.x * scale.x, -jitter.y * scale.y};
    constants.recombineLayer = {
        static_cast<float>(plan.gatherSize.x), static_cast<float>(plan.gatherSize.y),
        static_cast<float>(inputs.frameIndex % RecombineNoisePeriod), 1.0f / inputs.bokeh->squeeze};
    constants.recombineCoc = {MaxDepthOfFieldRecombineRadius * encodedToGather, encodedToGather,
                              divisor, inputs.historyRejectionBoost};
    constants.recombineFocus = {model.infinityRadius * basis, model.minForegroundRadius * basis,
                                model.maxBackgroundRadius * basis, model.focusDistance};
    constants.recombineBlur = {model.depthBlurRadius * basis, model.depthBlurExponent,
                               inputs.depthTransform.z, -inputs.depthTransform.w};
    constants.recombineOffset = {model.inFocusRadius * basis, 0.0f, 0.0f, 0.0f};
    return constants;
}

bool DepthOfFieldRecombines(const DepthOfFieldPlan& plan) noexcept {
    return plan.enabled &&
           (plan.recombineQuality > 0 || plan.gatherForeground || plan.gatherBackground);
}

Result<GraphTexture>
AddDepthOfFieldRecombinePass(RenderGraph& graph, PipelineCache& cache, ShaderSet& shaders,
                             const DepthOfFieldShaders& opened,
                             const DepthOfFieldRecombineInputs& inputs) noexcept {
    using ResultType = Result<GraphTexture>;
    if (!opened.IsOpen() || inputs.sceneColor.IsNull() || inputs.sceneDepth.IsNull() ||
        inputs.plan == nullptr || inputs.model == nullptr || inputs.bokeh == nullptr ||
        inputs.depthTransform.z == 0.0f || inputs.viewRectMin.x < 0 || inputs.viewRectMin.y < 0 ||
        !DepthOfFieldRecombines(*inputs.plan)) {
        return ResultType::Failure(ErrorCode::InvalidArgument);
    }

    const DepthOfFieldPlan& plan = *inputs.plan;
    const DepthOfFieldGatherLayers& layers = inputs.layers;
    if (inputs.viewRectMin.x + plan.fullSize.x > inputs.bufferSize.x ||
        inputs.viewRectMin.y + plan.fullSize.y > inputs.bufferSize.y ||
        (ReadsSetupFull(plan) && inputs.setupFull.IsNull()) ||
        !ValidLayer(plan.gatherForeground, plan.alpha, layers.foreground) ||
        !ValidLayer(plan.gatherHoleFilling, plan.alpha, layers.holeFilling) ||
        !ValidLayer(plan.gatherBackground, plan.alpha, layers.background) ||
        (plan.gatherSlightOutOfFocus && layers.slightOutOfFocus.color.IsNull())) {
        return ResultType::Failure(ErrorCode::InvalidArgument);
    }

    // 뒤에서 광선 축 bloom·가시화가 이 색에 그린다.
    auto target = CreateTarget(graph, true, inputs.bufferSize, DepthOfFieldColorFormat,
                               "SceneColorDepthOfField", true);
    auto* parameters = graph.AllocateParameters<DepthOfFieldRecombineParameters>();
    if (!target || parameters == nullptr) {
        return ResultType::Failure(!target ? target.Error() : ErrorCode::OutOfMemory);
    }

    // view가 텍스처보다 작으면 밖을 장면 색 clear로 채운다(합치기는 view 안만 쓴다).
    if (plan.fullSize.x < inputs.bufferSize.x || plan.fullSize.y < inputs.bufferSize.y) {
        GraphColorTarget outside;
        outside.texture = target.Value().texture;
        outside.clear = RendererSceneColorClear;
        GraphPassAccesses accesses(graph);
        accesses.ColorTarget(outside);
        if (auto cleared =
                graph.AddPass(DepthOfFieldRecombineClearPassName, GraphPassKind::Raster,
                              GraphPassFlags::None, accesses, [](GraphPassContext&) noexcept {});
            !cleared) {
            return ResultType::Failure(cleared.Error());
        }
    }

    const bool bokeh = plan.recombineBokeh && !inputs.luts.pixelToCoc.IsNull();
    const SamplerOverride bilinear = BilinearSampler(graphics::AddressMode::Clamp);
    parameters->dofRecombineColor.texture =
        ReadsSetupFull(plan) ? inputs.setupFull : inputs.sceneColor;
    parameters->dofRecombineDepth.texture = inputs.sceneDepth;
    parameters->dofRecombineBokehLut.texture = bokeh ? inputs.luts.pixelToCoc : GraphTexture{};
    parameters->dofRecombineForeground.texture = layers.foreground.color;
    parameters->dofRecombineForeground.sampler = bilinear;
    parameters->dofRecombineForegroundAlpha.texture = layers.foreground.alpha;
    parameters->dofRecombineForegroundAlpha.sampler = bilinear;
    parameters->dofRecombineHoles.texture = layers.holeFilling.color;
    parameters->dofRecombineHoles.sampler = bilinear;
    parameters->dofRecombineHolesAlpha.texture = layers.holeFilling.alpha;
    parameters->dofRecombineHolesAlpha.sampler = bilinear;
    parameters->dofRecombineSlight.texture = layers.slightOutOfFocus.color;
    parameters->dofRecombineBackground.texture = layers.background.color;
    parameters->dofRecombineBackground.sampler = bilinear;
    parameters->dofRecombineBackgroundAlpha.texture = layers.background.alpha;
    parameters->dofRecombineBackgroundAlpha.sampler = bilinear;
    parameters->dofRecombineTarget.view = target.Value().write;
    const DepthOfFieldRecombineConstants constants = ComputeDepthOfFieldRecombineConstants(inputs);
    const DepthOfFieldShaders::Pass& pass = opened.recombine[DepthOfFieldRecombinePermutation(
        static_cast<uint32>(plan.recombineQuality), plan.gatherForeground, plan.gatherBackground,
        bokeh, plan.alpha)];
    if (auto added = AddComputeParametersPass(
            graph, cache, shaders, pass.entry, *pass.map, RecombineBindingNames(), parameters,
            &constants, GroupsOf(plan.fullSize), DepthOfFieldRecombinePassName,
            "depth of field recombine");
        !added) {
        return ResultType::Failure(added.Error());
    }

    return ResultType::Success(target.Value().texture);
}

} // namespace rocks::render
