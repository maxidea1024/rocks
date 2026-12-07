#include <Renderer/Upscaler.h>

#include <Core/Diagnostics/Log.h>
#include <RenderBase/FullscreenPass.h>
#include <Renderer/RendererLog.h>
#include <Renderer/ViewResolution.h>
#include <RendererShaders/RendererShaderParameters.h>

// 내장 spatial 업스케일러다(Docs/Design/Renderer 29.8절 RS6c).
namespace rocks::render {

namespace {

TraceScopeName SpatialUpscalePassName("Renderer.PostUpscale");

bool IsKnownUpscaleMethod(UpscaleMethod method) noexcept {
    return method == UpscaleMethod::Nearest || method == UpscaleMethod::Bilinear ||
           method == UpscaleMethod::CatmullRom;
}

} // namespace

SpatialUpscaler::SpatialUpscaler(const GraphicsPipelineRequest& request, uint32 inputSlot,
                                 UpscaleMethod method) noexcept
    : request(request), inputSlot(inputSlot), method(method) {
}

UpscalerCaps SpatialUpscaler::QueryCaps(const graphics::DeviceCaps& caps) const noexcept {
    // 전체 화면 그리기 하나라 장치 능력과 무관하다.
    static_cast<void>(caps);
    UpscalerCaps out;
    out.supported = true;
    out.kind = UpscalerKind::Spatial;
    out.minFraction = ViewMinResolutionFraction;
    out.maxFraction = ViewMaxResolutionFraction;
    return out;
}

Result<UpscalePlan> SpatialUpscaler::Configure(const UpscaleConfig& config) const noexcept {
    ScaledViewRect rect;
    if (!ScaleViewRect(IntVec2(0, 0), config.outputSize, config.fraction, rect)) {
        return Result<UpscalePlan>::Failure(ErrorCode::InvalidArgument);
    }

    UpscalePlan plan;
    plan.renderSize = rect.size;
    plan.fraction = config.fraction;
    return Result<UpscalePlan>::Success(plan);
}

Result<GraphTexture> SpatialUpscaler::AddPasses(RenderGraph& graph, PipelineCache& cache,
                                                const UpscaleInputs& inputs) noexcept {
    if (inputs.color.IsNull() || inputs.colorRectMin.x != 0 || inputs.colorRectMin.y != 0 ||
        (inputs.swapChain.IsNull() && inputs.outputTexture.IsNull()) ||
        inputs.outputRectMin.x < 0 || inputs.outputRectMin.y < 0 ||
        !IsViewResolutionValid(inputs.renderSize, inputs.outputSize) ||
        !IsKnownUpscaleMethod(method)) {
        Log::Error(LogRenderer,
                   "Renderer spatial upscale inputs are invalid (color, origin rectangle, output, "
                   "render {RenderX}x{RenderY} to output {OutputX}x{OutputY}, method {Method}); "
                   "the view is not displayed",
                   inputs.renderSize.x, inputs.renderSize.y, inputs.outputSize.x,
                   inputs.outputSize.y, static_cast<int32>(method));
        return Result<GraphTexture>::Failure(ErrorCode::InvalidArgument);
    }

    const GraphLoadAction load =
        inputs.clearOutput ? GraphLoadAction::Clear : GraphLoadAction::Load;
    GraphPassAccesses accesses(graph);
    accesses.Texture(inputs.color, graphics::ResourceAccess::SrvGraphics);
    if (!inputs.swapChain.IsNull()) {
        accesses.SwapChainTarget(inputs.swapChain, load, inputs.clear);
    } else {
        GraphColorTarget color;
        color.texture = inputs.outputTexture;
        color.load = load;
        color.clear = inputs.clear;
        accesses.ColorTarget(color);
    }

    PostUpscaleConstants constants;
    constants.area = {inputs.outputRectMin.x, inputs.outputRectMin.y, static_cast<int32>(method),
                      1};
    constants.sizes = {
        static_cast<float>(inputs.renderSize.x), static_cast<float>(inputs.renderSize.y),
        static_cast<float>(inputs.outputSize.x), static_cast<float>(inputs.outputSize.y)};
    const graphics::Viewport viewport{static_cast<float>(inputs.outputRectMin.x),
                                      static_cast<float>(inputs.outputRectMin.y),
                                      static_cast<float>(inputs.outputSize.x),
                                      static_cast<float>(inputs.outputSize.y),
                                      0.0f,
                                      1.0f};
    const graphics::ScissorRect scissor{
        static_cast<uint32>(inputs.outputRectMin.x), static_cast<uint32>(inputs.outputRectMin.y),
        static_cast<uint32>(inputs.outputSize.x), static_cast<uint32>(inputs.outputSize.y)};
    const GraphTexture input = inputs.color;
    const uint32 slot = inputSlot;
    auto added = graph.AddFullscreenPass(
        SpatialUpscalePassName, GraphPassFlags::None, accesses, cache, request,
        [=](GraphPassContext& pass) noexcept {
            graphics::CommandContext& commands = pass.Commands();
            commands.SetViewport(viewport);
            commands.SetScissor(scissor);
            commands.SetTexture(graphics::ShaderStage::Pixel, slot, pass.Texture(input));
            if (!commands.SetDrawConstants(graphics::DrawConstantBytes(constants))) {
                Log::Error(LogRenderer, "Renderer spatial upscale constants could not be set");
            }
        });
    if (!added) {
        return Result<GraphTexture>::Failure(added.Error());
    }

    return Result<GraphTexture>::Success(inputs.outputTexture);
}

void SpatialUpscaler::RetireView(ViewId view) noexcept {
    // 이력이 없다.
    static_cast<void>(view);
}

} // namespace rocks::render
