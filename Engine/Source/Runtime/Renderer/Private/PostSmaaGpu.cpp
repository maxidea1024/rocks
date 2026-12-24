#include <Renderer/PostSmaaGpu.h>

#include "PostPassHelpers.h"

#include <Core/Diagnostics/Log.h>
#include <Graphics/ShaderBindings.h>
#include <RenderBase/FullscreenPass.h>
#include <Renderer/PostSmaa.h>
#include <Renderer/RendererLog.h>
#include <RendererShaders/RendererShaderParameters.h>
#include <RendererShaders/RendererShaderTypes.h>

// SMAA 1x pass 셋(Docs/Design/Renderer 53.8절 FU8)이다.
namespace rocks::render {

namespace {

TraceScopeName SmaaEdgePassName("Renderer.PostSmaaEdge");
TraceScopeName SmaaWeightPassName("Renderer.PostSmaaWeight");
TraceScopeName SmaaBlendPassName("Renderer.PostSmaaBlend");

constexpr uint32 MaxSmaaReads = 3;

struct SmaaSlotName {
    const char* name = nullptr;
    uint32* slot = nullptr;
};

struct SmaaRead {
    GraphTexture texture{};
    uint32 slot = 0;
};

Result<void> OpenSmaaShader(ShaderSet& shaders, shader::ShaderTypeName type,
                            graphics::PixelFormat format, Span<const SmaaSlotName> slots,
                            GraphicsPipelineRequest& out) noexcept {
    auto entry = shaders.FindEntry(type.hash, shader::NoVertexInputType);
    if (!entry) {
        Log::Error(LogRenderer,
                   "Renderer post chain needs {Type} in the engine shader set (recook the engine "
                   "shaders): {Error}",
                   type.name, ErrorCodeName(entry.Error()));
        return Result<void>::Failure(entry.Error());
    }

    auto request = FullscreenPipelineRequest(shaders, entry.Value(), format);
    const shader::ShaderBindingLayout* layout = shaders.BindingLayout(entry.Value());
    if (!request || layout == nullptr) {
        Log::Error(LogRenderer, "Renderer SMAA pipeline request failed ({Type})", type.name);
        return Result<void>::Failure(!request ? request.Error() : ErrorCode::NotFound);
    }

    for (const SmaaSlotName& slot : slots) {
        auto found = graphics::FindTextureSlot(*layout, slot.name);
        if (!found) {
            Log::Error(LogRenderer, "Renderer post shader {Type} has no texture {Name}: {Error}",
                       type.name, slot.name, ErrorCodeName(found.Error()));
            return Result<void>::Failure(found.Error());
        }

        *slot.slot = found.Value();
    }

    out = request.Value();
    out.state.drawConstantBytes = sizeof(PostSmaaConstants);
    return Result<void>::Success();
}

Result<GraphTexture> CreateSmaaTarget(RenderGraph& graph, IntVec2 size,
                                      graphics::PixelFormat format, const char* name) noexcept {
    graphics::TextureDesc desc;
    desc.width = static_cast<uint32>(size.x);
    desc.height = static_cast<uint32>(size.y);
    desc.format = format;
    desc.usage = graphics::TextureUsage::RenderTarget;
    return graph.CreateTexture(desc, name);
}

struct SmaaDraw {
    SmaaRead reads[MaxSmaaReads];
    uint32 readCount = 0;
    IntVec2 min;
    IntVec2 size;
    PostSmaaConstants constants{};
};

// accesses에는 색 대상만 들어 있다.
Result<void> AddSmaaDraw(RenderGraph& graph, PipelineCache& cache, TraceScopeName& name,
                         const GraphicsPipelineRequest& request, GraphPassAccesses& accesses,
                         const SmaaDraw& draw) noexcept {
    for (uint32 index = 0; index < draw.readCount; ++index) {
        accesses.Texture(draw.reads[index].texture, graphics::ResourceAccess::SrvGraphics);
    }

    auto added = graph.AddFullscreenPass(
        name, GraphPassFlags::None, accesses, cache, request,
        [draw](GraphPassContext& pass) noexcept {
            graphics::CommandContext& commands = pass.Commands();
            commands.SetViewport(graphics::Viewport{
                static_cast<float>(draw.min.x), static_cast<float>(draw.min.y),
                static_cast<float>(draw.size.x), static_cast<float>(draw.size.y), 0.0f, 1.0f});
            commands.SetScissor(graphics::ScissorRect{
                static_cast<uint32>(draw.min.x), static_cast<uint32>(draw.min.y),
                static_cast<uint32>(draw.size.x), static_cast<uint32>(draw.size.y)});
            for (uint32 index = 0; index < draw.readCount; ++index) {
                commands.SetTexture(graphics::ShaderStage::Pixel, draw.reads[index].slot,
                                    pass.Texture(draw.reads[index].texture));
            }

            if (!commands.SetDrawConstants(graphics::DrawConstantBytes(draw.constants))) {
                Log::Error(LogRenderer, "Renderer SMAA constants could not be set");
            }
        });
    return added ? Result<void>::Success() : Result<void>::Failure(added.Error());
}

} // namespace

Result<void> OpenSmaa(ShaderSet& shaders, SmaaShaders& out) noexcept {
    SmaaShaders opened;
    const SmaaSlotName edgeSlots[] = {{PostSceneColorName, &opened.edgeSceneSlot}};
    const SmaaSlotName weightSlots[] = {{SmaaEdgesName, &opened.weightEdgesSlot},
                                        {SmaaAreaName, &opened.weightAreaSlot}};
    const SmaaSlotName blendSlots[] = {{PostLdrColorName, &opened.blendColorSlot},
                                       {SmaaEdgesName, &opened.blendEdgesSlot},
                                       {SmaaWeightsName, &opened.blendWeightsSlot}};
    if (auto edge = OpenSmaaShader(shaders, PostSmaaEdgePixelType, SmaaEdgeFormat,
                                   Span<const SmaaSlotName>(edgeSlots), opened.edge);
        !edge) {
        return edge;
    }

    if (auto weight = OpenSmaaShader(shaders, PostSmaaWeightPixelType, SmaaWeightFormat,
                                     Span<const SmaaSlotName>(weightSlots), opened.weight);
        !weight) {
        return weight;
    }

    if (auto blend = OpenSmaaShader(shaders, PostSmaaBlendPixelType, SmaaWeightFormat,
                                    Span<const SmaaSlotName>(blendSlots), opened.blend);
        !blend) {
        return blend;
    }

    out = opened;
    return Result<void>::Success();
}

Result<GraphTexture> AddSmaaAreaTexture(RenderGraph& graph) noexcept {
    auto texels = graph.Arena().TryNewArray<uint8>(SmaaAreaBytes);
    if (!texels) {
        return Result<GraphTexture>::Failure(texels.Error());
    }

    (void)BuildSmaaAreaTexels(texels.Value());
    graphics::TextureDesc desc;
    desc.width = static_cast<uint32>(SmaaAreaWidth);
    desc.height = static_cast<uint32>(SmaaAreaHeight);
    desc.format = SmaaAreaFormat;
    desc.usage = graphics::TextureUsage::Sampled;
    auto texture = graph.CreateTexture(desc, "SmaaArea");
    if (!texture) {
        return texture;
    }

    if (auto uploaded = graph.UploadTexture(
            texture.Value(), 0, Span<const uint8>(texels.Value().Data(), SmaaAreaBytes));
        !uploaded) {
        return Result<GraphTexture>::Failure(uploaded.Error());
    }

    return texture;
}

Result<SmaaResult> AddSmaaPasses(RenderGraph& graph, PipelineCache& cache,
                                 const SmaaShaders& opened, const SmaaInputs& inputs) noexcept {
    if (inputs.sceneColor.IsNull() || inputs.color.IsNull() || inputs.size.x <= 0 ||
        inputs.size.y <= 0 || (inputs.swapChain.IsNull() && inputs.outputTexture.IsNull())) {
        Log::Error(LogRenderer, "Renderer SMAA has no scene color, tone mapped color, size or "
                                "output");
        return Result<SmaaResult>::Failure(ErrorCode::InvalidArgument);
    }

    GraphTexture area = inputs.area;
    if (area.IsNull()) {
        auto built = AddSmaaAreaTexture(graph);
        if (!built) {
            return Result<SmaaResult>::Failure(built.Error());
        }

        area = built.Value();
    }

    auto edges = CreateSmaaTarget(graph, inputs.size, SmaaEdgeFormat, "SmaaEdges");
    auto weights = CreateSmaaTarget(graph, inputs.size, SmaaWeightFormat, "SmaaWeights");
    if (!edges || !weights) {
        return Result<SmaaResult>::Failure(!edges ? edges.Error() : weights.Error());
    }

    const SmaaPreset preset = MakeSmaaPreset(inputs.settings.quality);
    PostSmaaConstants shared{};
    shared.options = {inputs.propagateAlpha ? 1 : 0, inputs.invertAlpha ? 1 : 0, preset.searchSteps,
                      preset.diagonalSteps};
    shared.extents = {static_cast<float>(inputs.size.x), static_cast<float>(inputs.size.y),
                      preset.threshold, preset.cornerRounding};

    SmaaDraw edge;
    edge.reads[0] = SmaaRead{inputs.sceneColor, opened.edgeSceneSlot};
    edge.readCount = 1;
    edge.size = inputs.size;
    edge.constants = shared;
    edge.constants.area = {inputs.sceneRectMin.x, inputs.sceneRectMin.y,
                           inputs.settings.edgeMode == SmaaEdgeMode::Luma ? 1 : 0, 0};
    GraphColorTarget target;
    target.texture = edges.Value();
    target.load = GraphLoadAction::DontCare;
    GraphPassAccesses edgeAccesses(graph);
    edgeAccesses.ColorTarget(target);
    if (auto added = AddSmaaDraw(graph, cache, SmaaEdgePassName, opened.edge, edgeAccesses, edge);
        !added) {
        return Result<SmaaResult>::Failure(added.Error());
    }

    SmaaDraw weight;
    weight.reads[0] = SmaaRead{edges.Value(), opened.weightEdgesSlot};
    weight.reads[1] = SmaaRead{area, opened.weightAreaSlot};
    weight.readCount = 2;
    weight.size = inputs.size;
    weight.constants = shared;
    target.texture = weights.Value();
    GraphPassAccesses weightAccesses(graph);
    weightAccesses.ColorTarget(target);
    if (auto added =
            AddSmaaDraw(graph, cache, SmaaWeightPassName, opened.weight, weightAccesses, weight);
        !added) {
        return Result<SmaaResult>::Failure(added.Error());
    }

    SmaaDraw blend;
    blend.reads[0] = SmaaRead{inputs.color, opened.blendColorSlot};
    blend.reads[1] = SmaaRead{edges.Value(), opened.blendEdgesSlot};
    blend.reads[2] = SmaaRead{weights.Value(), opened.blendWeightsSlot};
    blend.readCount = 3;
    blend.min = inputs.outputMin;
    blend.size = inputs.size;
    blend.constants = shared;
    blend.constants.area = {inputs.outputMin.x, inputs.outputMin.y,
                            static_cast<int32>(inputs.settings.visualization),
                            inputs.linearOutput ? 1 : 0};
    GraphPassAccesses blendAccesses(graph);
    if (!inputs.swapChain.IsNull()) {
        blendAccesses.SwapChainTarget(inputs.swapChain, inputs.load, inputs.clear);
    } else {
        GraphColorTarget output;
        output.texture = inputs.outputTexture;
        output.load = inputs.load;
        output.clear = inputs.clear;
        blendAccesses.ColorTarget(output);
    }

    if (auto added = AddSmaaDraw(graph, cache, SmaaBlendPassName,
                                 post_pass::WithColorFormat(opened.blend, inputs.outputFormat),
                                 blendAccesses, blend);
        !added) {
        return Result<SmaaResult>::Failure(added.Error());
    }

    SmaaResult result;
    result.edges = edges.Value();
    result.weights = weights.Value();
    return Result<SmaaResult>::Success(result);
}

} // namespace rocks::render
