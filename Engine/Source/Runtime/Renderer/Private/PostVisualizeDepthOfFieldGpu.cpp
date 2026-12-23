#include <Renderer/PostVisualizeDepthOfFieldGpu.h>

#include "PostPassHelpers.h"

#include <Core/Diagnostics/Log.h>
#include <Graphics/ShaderBindings.h>
#include <RenderBase/FullscreenPass.h>
#include <Renderer/PostChainGpu.h>
#include <Renderer/RendererGpu.h>
#include <Renderer/RendererLog.h>
#include <RendererShaders/RendererShaderParameters.h>
#include <RendererShaders/RendererShaderTypes.h>

// DOF 가시화 색 PS(Docs/Design/Renderer 51.5.11절 PP2f)다.
namespace rocks::render {

namespace {

TraceScopeName VisualizeDepthOfFieldPassName("Renderer.VisualizeDepthOfField");

} // namespace

Result<void> OpenVisualizeDepthOfField(ShaderSet& shaders,
                                       VisualizeDepthOfFieldShaders& out) noexcept {
    auto entry = shaders.FindEntry(VisualizeDepthOfFieldPixelType.hash, shader::NoVertexInputType);
    if (!entry) {
        Log::Error(LogRenderer,
                   "Renderer post chain needs {Type} in the engine shader set (recook the engine "
                   "shaders): {Error}",
                   VisualizeDepthOfFieldPixelType.name, ErrorCodeName(entry.Error()));
        return Result<void>::Failure(entry.Error());
    }

    auto request = FullscreenPipelineRequest(shaders, entry.Value(), PostLdrFormat);
    const shader::ShaderBindingLayout* layout = shaders.BindingLayout(entry.Value());
    if (!request || layout == nullptr) {
        Log::Error(LogRenderer, "Renderer depth of field visualization pipeline request failed");
        return Result<void>::Failure(!request ? request.Error() : ErrorCode::NotFound);
    }

    auto color = graphics::FindTextureSlot(*layout, VisualizeSceneColorName);
    auto depth = graphics::FindTextureSlot(*layout, VisualizeSceneDepthName);
    if (!color || !depth) {
        const ErrorCode error = !color ? color.Error() : depth.Error();
        Log::Error(LogRenderer,
                   "Renderer depth of field visualization shader has no texture {Name}: {Error}",
                   !color ? VisualizeSceneColorName : VisualizeSceneDepthName,
                   ErrorCodeName(error));
        return Result<void>::Failure(error);
    }

    out.request = request.Value();
    out.request.state.drawConstantBytes = sizeof(VisualizeDepthOfFieldConstants);
    out.colorSlot = color.Value();
    out.depthSlot = depth.Value();
    return Result<void>::Success();
}

Result<void> AddVisualizeDepthOfFieldPass(RenderGraph& graph, PipelineCache& cache,
                                          const VisualizeDepthOfFieldShaders& opened,
                                          const VisualizeDepthOfFieldPassInputs& inputs) noexcept {
    const DepthOfFieldVisualization& values = *inputs.visualization;
    VisualizeDepthOfFieldConstants constants{};
    constants.depthRect = {inputs.depthMin.x, inputs.depthMin.y, inputs.depthSize.x,
                           inputs.depthSize.y};
    constants.target = {static_cast<float>(inputs.size.x), static_cast<float>(inputs.size.y),
                        values.inverseDepth.x, values.inverseDepth.y};
    constants.focus = {values.focalDistance, values.focalRegion, values.nearTransition,
                       values.farTransition};
    GraphPassAccesses accesses(graph);
    accesses.Texture(inputs.color, graphics::ResourceAccess::SrvGraphics)
        .Texture(inputs.depth, graphics::ResourceAccess::SrvGraphics);
    GraphColorTarget target;
    target.texture = inputs.output;
    target.load = GraphLoadAction::DontCare;
    accesses.ColorTarget(target);
    const GraphTexture color = inputs.color;
    const GraphTexture depth = inputs.depth;
    const uint32 colorSlot = opened.colorSlot;
    const uint32 depthSlot = opened.depthSlot;
    const IntVec2 size = inputs.size;
    auto added = graph.AddFullscreenPass(
        VisualizeDepthOfFieldPassName, GraphPassFlags::None, accesses, cache,
        post_pass::WithColorFormat(opened.request, inputs.format),
        [=](GraphPassContext& pass) noexcept {
            graphics::CommandContext& commands = pass.Commands();
            commands.SetViewport(graphics::Viewport{0.0f, 0.0f, static_cast<float>(size.x),
                                                    static_cast<float>(size.y), 0.0f, 1.0f});
            commands.SetScissor(graphics::ScissorRect{0, 0, static_cast<uint32>(size.x),
                                                      static_cast<uint32>(size.y)});
            commands.SetTexture(graphics::ShaderStage::Pixel, colorSlot, pass.Texture(color));
            commands.SetTexture(graphics::ShaderStage::Pixel, depthSlot, pass.Texture(depth));
            if (!commands.SetDrawConstants(graphics::DrawConstantBytes(constants))) {
                Log::Error(LogRenderer,
                           "Renderer depth of field visualization constants could not be set");
            }
        });
    return added ? Result<void>::Success() : Result<void>::Failure(added.Error());
}

} // namespace rocks::render
