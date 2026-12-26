#include <Renderer/LensDistortionGpu.h>

#include "ComputeParametersPass.h"
#include "PostPassHelpers.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <RenderBase/EngineShaderTypes.h>
#include <RenderBase/FullscreenPass.h>
#include <RenderGraph/GraphPassAccesses.h>
#include <Renderer/RendererGpu.h>
#include <Renderer/RendererLog.h>
#include <RendererShaders/LensShaderParameters.h>
#include <RendererShaders/LensShaderParameters.shaderparams.h>

// 렌즈 왜곡 pass(Docs/Design/Renderer 51.7.5절 PP4c)다.
namespace rocks::render {

namespace {

using post_pass::CreateTarget;
using post_pass::GroupsOf;
using post_pass::OpenPass;

TraceScopeName LensDistortionLutPassName("Renderer.LensDistortionLut");
TraceScopeName LensDistortionPassName("Renderer.LensDistortion");
TraceScopeName HitProxyDistortPassName("Renderer.HitProxyDistort");
TraceScopeName LensWarpPassName("Renderer.LensWarp");

graphics::PipelineBindingNames LutBindingNames() noexcept {
    graphics::PipelineBindingNames names;
    names.writableTextures[0] = "lensDistortionLutTarget";
    return names;
}

graphics::PipelineBindingNames HitProxyBindingNames() noexcept {
    graphics::PipelineBindingNames names;
    names.writableTextures[0] = "hitProxyDistortedIds";
    names.writableTextures[1] = "hitProxyDistortedDepth";
    names.writableTextures[2] = "hitProxyDistortedSections";
    return names;
}

graphics::PipelineBindingNames WarpBindingNames() noexcept {
    graphics::PipelineBindingNames names;
    names.writableTextures[0] = "lensWarpTarget";
    return names;
}

// pass 람다가 값으로 잡는 왜곡 그리기 기록이다.
struct DistortionRecord {
    const ShaderResourceMap* resourceMap = nullptr;
    const LensDistortionParameters* parameters = nullptr;
    graphics::PipelineHandle pipeline;
    graphics::Viewport viewport;
    graphics::ScissorRect scissor;
    LensDistortionConstants constants{};
};

void ExecuteDistortion(GraphPassContext& pass, const DistortionRecord& record) noexcept {
    graphics::CommandContext& commands = pass.Commands();
    commands.SetPipeline(record.pipeline);
    commands.SetViewport(record.viewport);
    commands.SetScissor(record.scissor);
    if (!pass.SetParameters(*record.resourceMap, record.parameters) ||
        !commands.SetDrawConstants(graphics::DrawConstantBytes(record.constants))) {
        Log::Error(LogRenderer, "Renderer lens distortion could not bind its resources; the view "
                                "is not shown this frame");
        return;
    }

    DrawFullscreenTriangle(commands);
}

} // namespace

Result<void> OpenLensDistortion(Allocator& allocator, ShaderSet& shaders,
                                const SharedConstantSlotTable& slots,
                                LensDistortionShaders& out) noexcept {
    LensDistortionShaders opened;
    auto lut =
        OpenPass(allocator, shaders, LensDistortionLutComputeType, 0,
                 shader::ShaderParameterLayoutOf<LensDistortionLutParameters>(), LutBindingNames());
    if (!lut) {
        return Result<void>::Failure(lut.Error());
    }

    opened.lut = Move(lut.Value());
    auto hitProxy = OpenPass(allocator, shaders, HitProxyDistortComputeType, 0,
                             shader::ShaderParameterLayoutOf<HitProxyDistortParameters>(),
                             HitProxyBindingNames());
    if (!hitProxy) {
        return Result<void>::Failure(hitProxy.Error());
    }

    opened.hitProxy = Move(hitProxy.Value());
    auto warp = OpenPass(allocator, shaders, LensWarpComputeType, 0,
                         shader::ShaderParameterLayoutOf<LensWarpParameters>(), WarpBindingNames());
    if (!warp) {
        return Result<void>::Failure(warp.Error());
    }

    opened.warp = Move(warp.Value());
    auto vertex = shaders.FindEntry(FullscreenTriangleVertexType.hash, shader::NoVertexInputType);
    auto pixel = shaders.FindEntry(LensDistortionPixelType.hash, shader::NoVertexInputType);
    if (!vertex || !pixel) {
        return Result<void>::Failure(!vertex ? vertex.Error() : pixel.Error());
    }

    opened.vertexEntry = vertex.Value();
    if (auto made = OpenFullscreenPixelShader(
            allocator, shaders, slots, vertex.Value(), pixel.Value(),
            shader::ShaderParameterLayoutOf<LensDistortionParameters>(),
            graphics::PipelineBindingNames{}, "lens distortion", opened.pixel);
        !made) {
        return made;
    }

    out = Move(opened);
    return Result<void>::Success();
}

Result<GraphTexture> AddLensDistortionLutPass(RenderGraph& graph, PipelineCache& cache,
                                              ShaderSet& shaders,
                                              const LensDistortionShaders& opened,
                                              const LensDistortionPlan& plan) noexcept {
    using ResultType = Result<GraphTexture>;
    if (!opened.IsOpen() || !plan.enabled) {
        return ResultType::Failure(ErrorCode::InvalidArgument);
    }

    auto target =
        CreateTarget(graph, true, plan.lutSize, LensDistortionLutFormat, "LensDistortionLut");
    auto* parameters = graph.AllocateParameters<LensDistortionLutParameters>();
    if (!target || parameters == nullptr) {
        return ResultType::Failure(!target ? target.Error() : ErrorCode::OutOfMemory);
    }

    parameters->lensDistortionLutTarget.view = target.Value().write;
    LensDistortionLutConstants constants{};
    constants.distortionLutSize = {plan.lutSize.x, plan.lutSize.y, 0, 0};
    constants.distortionTangents = {
        static_cast<float>(plan.tanHalfFov[0]), static_cast<float>(plan.tanHalfFov[1]),
        static_cast<float>(1.0 / plan.tanHalfFov[0]), static_cast<float>(1.0 / plan.tanHalfFov[1])};
    constants.distortionPanini = {
        static_cast<float>(plan.paniniDistance), static_cast<float>(plan.paniniVerticalCompression),
        static_cast<float>(plan.screenScale), static_cast<float>(1.0 / plan.screenScale)};
    if (auto added = AddComputeParametersPass(
            graph, cache, shaders, opened.lut.entry, *opened.lut.map, LutBindingNames(), parameters,
            &constants, GroupsOf(plan.lutSize), LensDistortionLutPassName, "lens distortion LUT");
        !added) {
        return ResultType::Failure(added.Error());
    }

    return ResultType::Success(target.Value().texture);
}

Result<void> AddLensDistortionPass(RenderGraph& graph, PipelineCache& cache, ShaderSet& shaders,
                                   const LensDistortionShaders& opened,
                                   const LensDistortionInputs& inputs) noexcept {
    if (!opened.IsOpen() || inputs.sceneColor.IsNull() || inputs.lut.IsNull() ||
        inputs.lutSize.x <= 0 || inputs.lutSize.y <= 0 ||
        inputs.swapChain.IsNull() == inputs.outputTexture.IsNull() || inputs.outputRectMin.x < 0 ||
        inputs.outputRectMin.y < 0 || inputs.outputSize.x <= 0 || inputs.outputSize.y <= 0) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto request = FullscreenPipelineRequest(shaders, opened.pixel.entry, inputs.outputFormat);
    if (!request) {
        return Result<void>::Failure(request.Error());
    }

    GraphicsPipelineRequest pipelineRequest = request.Value();
    pipelineRequest.vertexEntry = opened.vertexEntry;
    pipelineRequest.state.drawConstantBytes = sizeof(LensDistortionConstants);
    auto pipeline = cache.FindOrCreate(pipelineRequest);
    if (!pipeline) {
        Log::Error(LogRenderer, "Renderer lens distortion pipeline could not be created: {Error}",
                   ErrorCodeName(pipeline.Error()));
        return Result<void>::Failure(pipeline.Error());
    }

    auto* parameters = graph.AllocateParameters<LensDistortionParameters>();
    if (parameters == nullptr) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    parameters->lensDistortionColor.texture = inputs.sceneColor;
    parameters->lensDistortionLut.texture = inputs.lut;
    GraphPassAccesses accesses(graph);
    const GraphLoadAction load =
        inputs.clearOutput ? GraphLoadAction::Clear : GraphLoadAction::Load;
    if (!inputs.swapChain.IsNull()) {
        accesses.SwapChainTarget(inputs.swapChain, load, inputs.clear);
    } else {
        GraphColorTarget color;
        color.texture = inputs.outputTexture;
        color.load = load;
        color.clear = inputs.clear;
        accesses.ColorTarget(color);
    }

    accesses.Texture(inputs.sceneColor, graphics::ResourceAccess::SrvGraphics)
        .Texture(inputs.lut, graphics::ResourceAccess::SrvGraphics);
    DistortionRecord record;
    record.resourceMap = opened.pixel.resourceMap.Get();
    record.parameters = parameters;
    record.pipeline = pipeline.Value();
    record.viewport = graphics::Viewport{static_cast<float>(inputs.outputRectMin.x),
                                         static_cast<float>(inputs.outputRectMin.y),
                                         static_cast<float>(inputs.outputSize.x),
                                         static_cast<float>(inputs.outputSize.y),
                                         0.0f,
                                         1.0f};
    record.scissor = graphics::ScissorRect{
        static_cast<uint32>(inputs.outputRectMin.x), static_cast<uint32>(inputs.outputRectMin.y),
        static_cast<uint32>(inputs.outputSize.x), static_cast<uint32>(inputs.outputSize.y)};
    record.constants.distortionRect = {inputs.outputRectMin.x, inputs.outputRectMin.y,
                                       inputs.outputSize.x, inputs.outputSize.y};
    record.constants.distortionOptions = {inputs.lutSize.x, inputs.lutSize.y,
                                          static_cast<int32>(inputs.method), 0};
    record.constants.distortionBorder = {inputs.outsideAlpha, 0.0f, 0.0f, 0.0f};
    auto added = graph.AddPass(
        LensDistortionPassName, GraphPassKind::Raster, GraphPassFlags::None, accesses,
        [record](GraphPassContext& pass) noexcept { ExecuteDistortion(pass, record); });
    return added ? Result<void>::Success() : Result<void>::Failure(added.Error());
}

Result<DistortedHitProxies> AddHitProxyDistortPass(RenderGraph& graph, PipelineCache& cache,
                                                   ShaderSet& shaders,
                                                   const LensDistortionShaders& opened,
                                                   GraphTexture ids, GraphTexture sections,
                                                   GraphTexture depth, IntVec2 size,
                                                   GraphTexture lut, IntVec2 lutSize) noexcept {
    using ResultType = Result<DistortedHitProxies>;
    if (!opened.IsOpen() || ids.IsNull() || sections.IsNull() || depth.IsNull() || lut.IsNull() ||
        size.x <= 0 || size.y <= 0 || lutSize.x <= 0 || lutSize.y <= 0) {
        return ResultType::Failure(ErrorCode::InvalidArgument);
    }

    auto idTarget =
        CreateTarget(graph, true, size, graphics::PixelFormat::RGBA8Unorm, "DistortedHitProxy");
    auto depthTarget =
        CreateTarget(graph, true, size, graphics::PixelFormat::R32Float, "DistortedHitProxyDepth");
    auto sectionTarget = CreateTarget(graph, true, size, graphics::PixelFormat::RGBA8Unorm,
                                      "DistortedHitProxySection");
    auto* parameters = graph.AllocateParameters<HitProxyDistortParameters>();
    if (!idTarget || !depthTarget || !sectionTarget || parameters == nullptr) {
        return ResultType::Failure(!idTarget        ? idTarget.Error()
                                   : !depthTarget   ? depthTarget.Error()
                                   : !sectionTarget ? sectionTarget.Error()
                                                    : ErrorCode::OutOfMemory);
    }

    parameters->hitProxyDistortIds.texture = ids;
    parameters->hitProxyDistortDepth.texture = depth;
    parameters->hitProxyDistortSections.texture = sections;
    parameters->hitProxyDistortLut.texture = lut;
    parameters->hitProxyDistortedIds.view = idTarget.Value().write;
    parameters->hitProxyDistortedDepth.view = depthTarget.Value().write;
    parameters->hitProxyDistortedSections.view = sectionTarget.Value().write;
    HitProxyDistortConstants constants{};
    constants.hitProxyDistortSizes = {size.x, size.y, lutSize.x, lutSize.y};
    if (auto added = AddComputeParametersPass(graph, cache, shaders, opened.hitProxy.entry,
                                              *opened.hitProxy.map, HitProxyBindingNames(),
                                              parameters, &constants, GroupsOf(size),
                                              HitProxyDistortPassName, "hit proxy distortion");
        !added) {
        return ResultType::Failure(added.Error());
    }

    DistortedHitProxies result;
    result.ids = idTarget.Value().texture;
    result.sections = sectionTarget.Value().texture;
    result.depth = depthTarget.Value().texture;
    return ResultType::Success(result);
}

Result<GraphTexture> AddLensWarpPass(RenderGraph& graph, PipelineCache& cache, ShaderSet& shaders,
                                     const LensDistortionShaders& opened,
                                     const LensWarpInputs& inputs) noexcept {
    using ResultType = Result<GraphTexture>;
    if (!opened.IsOpen() || inputs.color.IsNull() || inputs.lut.IsNull() || inputs.rectMin.x < 0 ||
        inputs.rectMin.y < 0 || inputs.rectSize.x <= 0 || inputs.rectSize.y <= 0 ||
        inputs.rectMin.x + inputs.rectSize.x > inputs.extent.x ||
        inputs.rectMin.y + inputs.rectSize.y > inputs.extent.y || inputs.lutSize.x <= 0 ||
        inputs.lutSize.y <= 0) {
        return ResultType::Failure(ErrorCode::InvalidArgument);
    }

    auto target = CreateTarget(graph, true, inputs.rectSize, RendererSceneColorFormat, "LensWarp");
    auto* parameters = graph.AllocateParameters<LensWarpParameters>();
    if (!target || parameters == nullptr) {
        return ResultType::Failure(!target ? target.Error() : ErrorCode::OutOfMemory);
    }

    parameters->lensWarpColor.texture = inputs.color;
    parameters->lensWarpLut.texture = inputs.lut;
    parameters->lensWarpTarget.view = target.Value().write;
    LensWarpConstants constants{};
    constants.warpRect = {inputs.rectMin.x, inputs.rectMin.y, inputs.rectSize.x, inputs.rectSize.y};
    constants.warpSizes = {inputs.extent.x, inputs.extent.y, inputs.lutSize.x, inputs.lutSize.y};
    constants.warpOptions = {inputs.straighten ? 1 : 0, 0, 0, 0};
    constants.warpOutside = {inputs.outside.x, inputs.outside.y, inputs.outside.z,
                             inputs.outside.w};
    if (auto added = AddComputeParametersPass(
            graph, cache, shaders, opened.warp.entry, *opened.warp.map, WarpBindingNames(),
            parameters, &constants, GroupsOf(inputs.rectSize), LensWarpPassName, "lens warp");
        !added) {
        return ResultType::Failure(added.Error());
    }

    return ResultType::Success(target.Value().texture);
}

} // namespace rocks::render
