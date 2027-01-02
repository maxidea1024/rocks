#include <Renderer/Upscaler.h>

#include "SlottedComputeGpu.h"
#include "TemporalResolveFlags.h"

#include <Core/Diagnostics/Log.h>
#include <RenderBase/ComputeDispatch.h>
#include <RenderBase/FullscreenPass.h>
#include <Renderer/CustomDepthGpu.h>
#include <Renderer/RenderView.h>
#include <Renderer/RendererLog.h>
#include <Renderer/ViewResolution.h>
#include <RendererShaders/RendererShaderParameters.h>
#include <RendererShaders/RendererShaderTypes.h>

// 내장 spatial·temporal 업스케일러다(Docs/Design/Renderer 29.8절 RS6c, 29.9절 RS6d1).
namespace rocks::render {

namespace {

TraceScopeName SpatialUpscalePassName("Renderer.PostUpscale");
TraceScopeName TemporalUpscalePassName("Renderer.PostTemporalAA");
TraceScopeName TemporalMainPassName("Renderer.PostTemporalAAMain");

// TAA dispatch 기록이다(pass 람다가 값으로 잡는다).
struct TemporalDispatch {
    TemporalUpscalerShaders shaders;
    GraphTexture sceneColor;
    GraphTexture depth;
    GraphTexture velocity;
    GraphTexture history;
    GraphTexture exposure;
    GraphTextureView stencil;
    GraphTextureView target;
    PostTemporalAAConstants constants;
    ComputeGroupCount groups;
};

// 같은 텍스처를 두 번 적지 않는다(history·노출 자리를 장면 색이 대신할 때).
void AddTemporalRead(GraphPassAccesses& accesses, GraphTexture* added, uint32& count,
                     GraphTexture texture) noexcept {
    for (uint32 index = 0; index < count; ++index) {
        if (added[index] == texture) {
            return;
        }
    }

    accesses.Texture(texture, graphics::ResourceAccess::SrvCompute);
    added[count] = texture;
    ++count;
}

bool IsKnownUpscaleMethod(UpscaleMethod method) noexcept {
    return method <= LastUpscaleMethod;
}

} // namespace

SpatialUpscaler::SpatialUpscaler(const GraphicsPipelineRequest& request, uint32 inputSlot,
                                 UpscaleMethod method, float softness, float sharpening) noexcept
    : request(request), inputSlot(inputSlot), method(method), softness(softness),
      sharpening(sharpening) {
}

UpscalerCaps SpatialUpscaler::QueryCaps(const graphics::DeviceCaps& caps) const noexcept {
    // 전체 화면 그리기 하나라 장치 능력과 무관하다.
    static_cast<void>(caps);
    UpscalerCaps out;
    out.supported = true;
    out.kind = UpscalerKind::Spatial;
    out.propagatesAlpha = true;
    out.orthographic = true;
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
    constants.alpha = {inputs.propagateAlpha ? 1 : 0,
                       inputs.propagateAlpha && inputs.invertAlpha ? 1 : 0, 0, 0};
    // 키우는 만큼만 Laplacian을 뺀다(크기가 같으면 0).
    const float areaRatio =
        (constants.sizes.x * constants.sizes.y) / (constants.sizes.z * constants.sizes.w);
    constants.resample = {softness * (1.0f - areaRatio), sharpening, 0.0f, 0.0f};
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

TemporalUpscaler::TemporalUpscaler(const TemporalUpscalerShaders& shaders, bool upsampling) noexcept
    : shaders(shaders), upsampling(upsampling) {
}

UpscalerCaps TemporalUpscaler::QueryCaps(const graphics::DeviceCaps& caps) const noexcept {
    // compute 하나와 RGBA16Float UAV다 — 모든 backend가 갖는다(29.9절).
    static_cast<void>(caps);
    UpscalerCaps out;
    out.supported = true;
    out.kind = UpscalerKind::Temporal;
    out.propagatesAlpha = true;
    out.orthographic = true;
    out.needsDepth = true;
    out.needsMotion = true;
    out.needsJitter = true;
    out.needsExposure = true;
    out.hdrInput = true;
    // Main은 크기를 바꾸지 않는다(비율 1 — spatial upscale은 사슬 몫).
    out.minFraction = upsampling ? ViewMinResolutionFraction : 1.0f;
    out.maxFraction = upsampling ? ViewMaxResolutionFraction : 1.0f;
    return out;
}

Result<UpscalePlan> TemporalUpscaler::Configure(const UpscaleConfig& config) const noexcept {
    if (!upsampling && config.fraction != 1.0f) {
        Log::Error(LogRenderer,
                   "Renderer temporal AA Main does not change the size (fraction {Fraction}); "
                   "use the spatial upscale after tone mapping",
                   config.fraction);
        return Result<UpscalePlan>::Failure(ErrorCode::InvalidArgument);
    }

    ScaledViewRect rect;
    if (!ScaleViewRect(IntVec2(0, 0), config.outputSize, config.fraction, rect)) {
        return Result<UpscalePlan>::Failure(ErrorCode::InvalidArgument);
    }

    UpscalePlan plan;
    plan.renderSize = rect.size;
    plan.fraction = config.fraction;
    return Result<UpscalePlan>::Success(plan);
}

Result<GraphTexture> TemporalUpscaler::AddPasses(RenderGraph& graph, PipelineCache& cache,
                                                 const UpscaleInputs& inputs) noexcept {
    static_cast<void>(cache);
    const bool history = !inputs.history.IsNull() && !inputs.resetHistory;
    if (inputs.color.IsNull() || inputs.depth.IsNull() || inputs.colorExtent.x <= 0 ||
        inputs.colorExtent.y <= 0 || inputs.colorRectMin.x < 0 || inputs.colorRectMin.y < 0 ||
        inputs.colorRectMin.x + inputs.renderSize.x > inputs.colorExtent.x ||
        inputs.colorRectMin.y + inputs.renderSize.y > inputs.colorExtent.y ||
        !IsViewResolutionValid(inputs.renderSize, inputs.outputSize) ||
        (!upsampling && inputs.renderSize != inputs.outputSize) || !(inputs.preExposure > 0.0f) ||
        (history && (inputs.historySize.x <= 0 || inputs.historySize.y <= 0 ||
                     !(inputs.historyPreExposure > 0.0f)))) {
        Log::Error(LogRenderer,
                   "Renderer temporal upscale inputs are invalid (color, depth, rectangle, render "
                   "{RenderX}x{RenderY} to output {OutputX}x{OutputY}, pre-exposure or history); "
                   "the view is not displayed",
                   inputs.renderSize.x, inputs.renderSize.y, inputs.outputSize.x,
                   inputs.outputSize.y);
        return Result<GraphTexture>::Failure(ErrorCode::InvalidArgument);
    }

    graphics::TextureDesc desc;
    desc.width = static_cast<uint32>(inputs.outputSize.x);
    desc.height = static_cast<uint32>(inputs.outputSize.y);
    desc.format = TemporalAAHistoryFormat;
    desc.usage = graphics::TextureUsage::Storage;
    auto output = graph.CreateTexture(desc, "PostTemporalAAHistory");
    if (!output) {
        return output;
    }

    graphics::TextureViewDesc writeDesc;
    writeDesc.access = graphics::ViewAccess::ReadWrite;
    auto write = graph.CreateTextureView(output.Value(), writeDesc);
    if (!write) {
        return Result<GraphTexture>::Failure(write.Error());
    }

    // reset이면 UE bCameraCut처럼 history를 무시한다 — 자리에는 장면 색을 묶는다(결과에 들어가지
    // 않는다). 노출이 없으면(새 view) lookup 1이다. velocity가 없으면(historyReset 프레임) 표지
    // bit로 전부 정적이다(UE BlackDummy와 같은 결과 — 0으로 읽히면 전부 동적이 되어 다음 프레임
    // antighost가 history를 버린다). 그 자리에도 장면 색을 묶는다.
    TemporalDispatch dispatch;
    dispatch.shaders = shaders;
    dispatch.sceneColor = inputs.color;
    dispatch.depth = inputs.depth;
    dispatch.velocity = inputs.motion.IsNull() ? inputs.color : inputs.motion;
    dispatch.history = history ? inputs.history : inputs.color;
    dispatch.exposure = inputs.exposure.IsNull() ? inputs.color : inputs.exposure;
    dispatch.stencil = inputs.stencil;
    if (dispatch.stencil.IsNull()) {
        // 정수 텍스처 자리라 장면 색으로 대신할 수 없다.
        auto empty = CreateEmptyCustomStencil(graph);
        if (!empty) {
            return Result<GraphTexture>::Failure(empty.Error());
        }

        dispatch.stencil = empty.Value();
    }

    dispatch.target = write.Value();
    dispatch.groups =
        GroupCountFor(desc.width, desc.height, PostTemporalAAGroupSide, PostTemporalAAGroupSide);
    const IntVec2 historySize = history ? inputs.historySize : inputs.colorExtent;
    const uint32 flags = (history ? 0u : temporal_resolve::FlagCut) |
                         (inputs.exposure.IsNull() ? 0u : temporal_resolve::FlagExposure) |
                         (inputs.motion.IsNull() ? temporal_resolve::FlagNoVelocity : 0u) |
                         (inputs.propagateAlpha ? temporal_resolve::FlagAlpha : 0u) |
                         (inputs.stencil.IsNull() ? 0u : temporal_resolve::FlagResponsive);
    PostTemporalAAConstants& constants = dispatch.constants;
    constants.clipToPrevClip = ToShaderMatrix(history ? inputs.clipToPrevClip : Mat4d::Identity());
    constants.inputRect = {inputs.colorRectMin.x, inputs.colorRectMin.y, inputs.renderSize.x,
                           inputs.renderSize.y};
    constants.extents = {inputs.colorExtent.x, inputs.colorExtent.y, inputs.outputSize.x,
                         inputs.outputSize.y};
    constants.jitterExposure = {
        inputs.jitter.x, inputs.jitter.y,
        static_cast<float>(inputs.frameIndex % temporal_resolve::QuantizationPeriod),
        1.0f / inputs.preExposure};
    constants.history = {static_cast<float>(historySize.x), static_cast<float>(historySize.y),
                         history ? inputs.preExposure / inputs.historyPreExposure : 1.0f,
                         static_cast<float>(flags)};

    GraphPassAccesses accesses(graph);
    GraphTexture added[5];
    uint32 count = 0;
    const GraphTexture reads[] = {dispatch.sceneColor, dispatch.depth, dispatch.velocity,
                                  dispatch.history, dispatch.exposure};
    for (const GraphTexture read : reads) {
        AddTemporalRead(accesses, added, count, read);
    }

    accesses.TextureView(dispatch.stencil, graphics::ResourceAccess::SrvCompute)
        .TextureView(dispatch.target, graphics::ResourceAccess::UavCompute);
    auto pass = graph.AddPass(
        upsampling ? TemporalUpscalePassName : TemporalMainPassName, GraphPassKind::Compute,
        GraphPassFlags::None, accesses, [dispatch](GraphPassContext& context) noexcept {
            graphics::CommandContext& commands = context.Commands();
            commands.SetPipeline(dispatch.shaders.pipeline.pipeline);
            commands.SetTexture(graphics::ShaderStage::Compute, dispatch.shaders.sceneColorSlot,
                                context.Texture(dispatch.sceneColor));
            commands.SetTexture(graphics::ShaderStage::Compute, dispatch.shaders.depthSlot,
                                context.Texture(dispatch.depth));
            commands.SetTexture(graphics::ShaderStage::Compute, dispatch.shaders.velocitySlot,
                                context.Texture(dispatch.velocity));
            commands.SetTexture(graphics::ShaderStage::Compute, dispatch.shaders.historySlot,
                                context.Texture(dispatch.history));
            commands.SetTexture(graphics::ShaderStage::Compute, dispatch.shaders.exposureSlot,
                                context.Texture(dispatch.exposure));
            commands.SetTexture(graphics::ShaderStage::Compute, dispatch.shaders.stencilSlot,
                                context.View(dispatch.stencil));
            commands.SetWritableTexture(dispatch.shaders.pipeline.writes[0],
                                        context.View(dispatch.target));
            if (!SetSlottedConstants(commands, dispatch.shaders.pipeline, dispatch.constants)) {
                Log::Error(LogRenderer, "Renderer temporal upscale constants could not be set; "
                                        "the pass is skipped");
                return;
            }

            commands.Dispatch(dispatch.groups.x, dispatch.groups.y, dispatch.groups.z);
        });
    if (!pass) {
        return Result<GraphTexture>::Failure(pass.Error());
    }

    return output;
}

void TemporalUpscaler::RetireView(ViewId view) noexcept {
    // 이력 수명은 RendererGpu가 맡는다(29.9절).
    static_cast<void>(view);
}

} // namespace rocks::render
