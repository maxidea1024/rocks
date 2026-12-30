#include <Renderer/MotionVectorOffsetGpu.h>

#include <Core/Diagnostics/Log.h>
#include <Graphics/ShaderBindings.h>
#include <RenderBase/FullscreenPass.h>
#include <Renderer/RendererGpu.h>
#include <Renderer/RendererLog.h>
#include <RendererShaders/RendererShaderParameters.h>
#include <RendererShaders/RendererShaderTypes.h>

// motion vector offset 합치기다(Docs/Design/Renderer 54.7절 TS5b).
namespace rocks::render {

namespace {

TraceScopeName MotionVectorOffsetMergePassName("Renderer.MotionVectorOffsetMerge");

} // namespace

Result<void> OpenMotionVectorOffset(ShaderSet& shaders, MotionVectorOffsetShaders& out) noexcept {
    auto entry = shaders.FindEntry(MotionVectorOffsetPixelType.hash, shader::NoVertexInputType);
    if (!entry) {
        Log::Error(LogRenderer,
                   "Renderer motion vector offset needs {Type} in the engine shader set (recook "
                   "the engine shaders): {Error}",
                   MotionVectorOffsetPixelType.name, ErrorCodeName(entry.Error()));
        return Result<void>::Failure(entry.Error());
    }

    auto request =
        FullscreenPipelineRequest(shaders, entry.Value(), graphics::PixelFormat::RGBA16Float);
    const shader::ShaderBindingLayout* layout = shaders.BindingLayout(entry.Value());
    if (!request || layout == nullptr) {
        Log::Error(LogRenderer, "Renderer motion vector offset pipeline request failed");
        return Result<void>::Failure(!request ? request.Error() : ErrorCode::NotFound);
    }

    MotionVectorOffsetShaders opened;
    const struct {
        const char* name;
        uint32* slot;
    } slots[] = {{MotionOffsetDepthName, &opened.depthSlot},
                 {MotionOffsetVelocityName, &opened.velocitySlot},
                 {MotionOffsetName, &opened.offsetSlot}};
    for (const auto& slot : slots) {
        auto found = graphics::FindTextureSlot(*layout, slot.name);
        if (!found) {
            Log::Error(LogRenderer, "Renderer motion vector offset has no texture {Name}: {Error}",
                       slot.name, ErrorCodeName(found.Error()));
            return Result<void>::Failure(found.Error());
        }

        *slot.slot = found.Value();
    }

    opened.request = request.Value();
    opened.request.state.drawConstantBytes = sizeof(MotionVectorOffsetConstants);
    opened.opened = true;
    out = opened;
    return Result<void>::Success();
}

Result<GraphTexture> AddMotionVectorOffsetPass(RenderGraph& graph, PipelineCache& cache,
                                               const MotionVectorOffsetShaders& opened,
                                               const MotionVectorOffsetInputs& inputs) noexcept {
    if (!opened.opened || inputs.depth.IsNull() || inputs.velocity.IsNull() ||
        inputs.offset.IsNull() || inputs.bufferSize.x <= 0 || inputs.bufferSize.y <= 0 ||
        inputs.renderSize.x <= 0 || inputs.renderSize.y <= 0 ||
        inputs.format == graphics::PixelFormat::Unknown) {
        Log::Error(LogRenderer, "Renderer motion vector offset got unopened shaders, a null "
                                "texture, an empty size or no format");
        return Result<GraphTexture>::Failure(ErrorCode::InvalidArgument);
    }

    graphics::TextureDesc desc;
    desc.width = static_cast<uint32>(inputs.bufferSize.x);
    desc.height = static_cast<uint32>(inputs.bufferSize.y);
    desc.format = inputs.format;
    desc.usage = inputs.usage;
    auto merged = graph.CreateTexture(desc, "SceneVelocityMerged");
    if (!merged) {
        return merged;
    }

    GraphColorTarget target;
    target.texture = merged.Value();
    target.clear = graphics::ClearColor{RendererVelocityNotWrittenMarker, 0.0f, 0.0f, 0.0f};
    GraphPassAccesses accesses(graph);
    accesses.ColorTarget(target)
        .Texture(inputs.depth, graphics::ResourceAccess::SrvGraphics)
        .Texture(inputs.velocity, graphics::ResourceAccess::SrvGraphics)
        .Texture(inputs.offset, graphics::ResourceAccess::SrvGraphics);

    MotionVectorOffsetConstants constants{};
    constants.viewRect = {inputs.viewRectMin.x, inputs.viewRectMin.y, inputs.renderSize.x,
                          inputs.renderSize.y};
    constants.clipToPrevClip = ToShaderMatrix(inputs.clipToPrevClip);
    GraphicsPipelineRequest request = opened.request;
    request.state.colorFormats[0] = inputs.format;
    const uint32 depthSlot = opened.depthSlot;
    const uint32 velocitySlot = opened.velocitySlot;
    const uint32 offsetSlot = opened.offsetSlot;
    const GraphTexture depth = inputs.depth;
    const GraphTexture velocity = inputs.velocity;
    const GraphTexture offset = inputs.offset;
    const IntVec2 rectMin = inputs.viewRectMin;
    const IntVec2 rectSize = inputs.renderSize;
    auto added = graph.AddFullscreenPass(
        MotionVectorOffsetMergePassName, GraphPassFlags::None, accesses, cache, request,
        [=](GraphPassContext& pass) noexcept {
            graphics::CommandContext& commands = pass.Commands();
            commands.SetViewport(graphics::Viewport{
                static_cast<float>(rectMin.x), static_cast<float>(rectMin.y),
                static_cast<float>(rectSize.x), static_cast<float>(rectSize.y), 0.0f, 1.0f});
            commands.SetScissor(graphics::ScissorRect{
                static_cast<uint32>(rectMin.x), static_cast<uint32>(rectMin.y),
                static_cast<uint32>(rectSize.x), static_cast<uint32>(rectSize.y)});
            commands.SetTexture(graphics::ShaderStage::Pixel, depthSlot, pass.Texture(depth));
            commands.SetTexture(graphics::ShaderStage::Pixel, velocitySlot, pass.Texture(velocity));
            commands.SetTexture(graphics::ShaderStage::Pixel, offsetSlot, pass.Texture(offset));
            if (!commands.SetDrawConstants(graphics::DrawConstantBytes(constants))) {
                Log::Error(LogRenderer, "Renderer motion vector offset constants could not be set");
            }
        });
    if (!added) {
        return Result<GraphTexture>::Failure(added.Error());
    }

    return merged;
}

} // namespace rocks::render
