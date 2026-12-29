#include <Renderer/VolumeLightmapSamplesGpu.h>

#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <Graphics/Device.h>
#include <Renderer/InstanceCullingGpu.h>
#include <Renderer/RendererGpu.h>
#include <Renderer/RendererLog.h>
#include <RendererShaders/VolumeLightmapShaderParameters.h>
#include <RendererShaders/VolumeLightmapShaderParameters.shaderparams.h>
#include <RendererShaders/VolumeLightmapShaderTypes.h>

// 볼륨 라이트맵 표본 구의 그래프 pass다(Docs/Design/Ignis 14.19.5절).
namespace rocks::render {

namespace {

TraceScopeName VolumeLightmapSamplesPassName("Renderer.VolumeLightmapSamples");

// 셰이더가 읽는 버퍼의 이름 자리다(VolumeLightmapSamplesParameters의 버퍼 칸과 같은 이름).
graphics::PipelineBindingNames VolumeLightmapSamplesBindingNames() noexcept {
    graphics::PipelineBindingNames names;
    names.bufferViews[0] = "volumeLightmapSampleBricks";
    names.bufferViews[1] = "volumeLightmapConstants";
    return names;
}

// 표본 하나의 사각형 정점 수(VolumeLightmapSamples.rsf 표)다.
constexpr uint32 VolumeLightmapSampleQuadVertices = 6;
// 벽돌 하나가 셰이더 버퍼에서 차지하는 낱말 수다.
constexpr usize VolumeLightmapSampleBrickWords = 2;
static_assert(sizeof(VolumeLightmapSampleBrick) == VolumeLightmapSampleBrickWords * sizeof(uint32),
              "VolumeLightmapSampleBrick must match the two words read by the shader");

// pass 람다가 값으로 잡는 기록이다.
struct VolumeLightmapSamplesRecord {
    SharedConstantBindings bindings;
    SharedConstantSlotMap slotMap;
    const ShaderResourceMap* resourceMap = nullptr;
    const VolumeLightmapSamplesParameters* parameters = nullptr;
    VolumeLightmapSamplesConstants constants{};
    graphics::Viewport viewport;
    graphics::ScissorRect scissor;
    graphics::PipelineHandle pipeline;
    uint32 vertexCount = 0;
    uint32 instanceCount = 0;
};

void ExecuteVolumeLightmapSamples(GraphPassContext& pass,
                                  const VolumeLightmapSamplesRecord& record) noexcept {
    graphics::CommandContext& commands = pass.Commands();
    commands.SetPipeline(record.pipeline);
    commands.SetViewport(record.viewport);
    commands.SetScissor(record.scissor);
    const bool bound =
        record.bindings.Apply(commands, record.slotMap).IsOk() &&
        commands.SetDrawConstants(graphics::DrawConstantBytes(record.constants)).IsOk() &&
        pass.SetParameters(*record.resourceMap, record.parameters).IsOk();
    if (!bound) {
        Log::Error(LogRenderer, "Renderer volume lightmap samples could not bind their resources; "
                                "the sample spheres are not drawn");
        return;
    }

    commands.Draw(record.vertexCount, record.instanceCount);
}

GraphicsPipelineRequest PipelineRequestFor(ShaderSet& shaders,
                                           const VolumeLightmapSamplesShaders& opened,
                                           const VolumeLightmapSamplesInputs& inputs) noexcept {
    GraphicsPipelineRequest request;
    request.set = &shaders;
    request.vertexEntry = opened.vertexEntry;
    request.pixelEntry = opened.pixelEntry;
    request.state.colorTargetCount = 1;
    request.state.colorFormats[0] = RendererSceneColorFormat;
    request.state.blend[0].writeMask = graphics::ColorWriteMask::Red |
                                       graphics::ColorWriteMask::Green |
                                       graphics::ColorWriteMask::Blue;
    request.state.sampleCount = inputs.sampleCount;
    request.state.depthFormat = inputs.depthFormat;
    request.state.depthStencil.depthTest = true;
    request.state.depthStencil.depthWrite = true;
    // UE CF_DepthNearOrEqual(reversed-Z)이다.
    request.state.depthStencil.depthCompare = graphics::CompareFunction::GreaterEqual;
    request.state.raster.cullMode = graphics::CullMode::None;
    request.state.bindings = VolumeLightmapSamplesBindingNames();
    request.state.drawConstantBytes = sizeof(VolumeLightmapSamplesConstants);
    return request;
}

} // namespace

Result<void> OpenVolumeLightmapSamples(Allocator& allocator, ShaderSet& shaders,
                                       const SharedConstantSlotTable& slots,
                                       VolumeLightmapSamplesShaders& out) noexcept {
    auto vertex =
        shaders.FindEntry(VolumeLightmapSamplesVertexType.hash, shader::NoVertexInputType);
    if (!vertex) {
        return Result<void>::Failure(vertex.Error());
    }

    auto pixel = shaders.FindEntry(VolumeLightmapSamplesPixelType.hash, shader::NoVertexInputType);
    if (!pixel) {
        return Result<void>::Failure(pixel.Error());
    }

    const shader::ShaderBindingLayout* stages[] = {shaders.BindingLayout(vertex.Value()),
                                                   shaders.BindingLayout(pixel.Value())};
    const char* reason = nullptr;
    auto slotMap = SharedConstantSlotMap::Build(slots, stages, &reason);
    if (!slotMap) {
        Log::Error(LogRenderer,
                   "Renderer volume lightmap samples shared constant map failed: {Reason}",
                   reason != nullptr ? reason : "no reason");
        return Result<void>::Failure(slotMap.Error());
    }

    auto resourceMap = ShaderResourceMap::Build(
        allocator, shader::ShaderParameterLayoutOf<VolumeLightmapSamplesParameters>(), stages,
        VolumeLightmapSamplesBindingNames(), &reason);
    if (!resourceMap) {
        Log::Error(LogRenderer, "Renderer volume lightmap samples resource map failed: {Reason}",
                   reason != nullptr ? reason : "no reason");
        return Result<void>::Failure(resourceMap.Error());
    }

    auto map = UniquePtr<ShaderResourceMap>::TryMake(allocator, Move(resourceMap.Value()));
    if (!map) {
        return Result<void>::Failure(map.Error());
    }

    out.vertexEntry = vertex.Value();
    out.pixelEntry = pixel.Value();
    out.slotMap = slotMap.Value();
    out.resourceMap = Move(map.Value());
    return Result<void>::Success();
}

Result<void> AddVolumeLightmapSamplesPass(RenderGraph& graph, PipelineCache& cache,
                                          ShaderSet& shaders,
                                          const VolumeLightmapSamplesShaders& opened,
                                          const VolumeLightmapSamplesInputs& inputs) noexcept {
    if (!opened.IsOpen() || inputs.bindings == nullptr || inputs.volumeConstants.IsNull() ||
        inputs.stack.IsNull() || inputs.ambient.IsNull() || inputs.brickSize == 0 ||
        inputs.texelBufferElements < VolumeLightmapSampleBrickWords) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (inputs.bricks.IsEmpty()) {
        return Result<void>::Success();
    }

    // OpenGL ES와 Vulkan은 65,536원소만 보장한다.
    const usize maxBricks = inputs.texelBufferElements / VolumeLightmapSampleBrickWords;
    if (inputs.bricks.Size() > maxBricks) {
        for (usize first = 0; first < inputs.bricks.Size(); first += maxBricks) {
            VolumeLightmapSamplesInputs part = inputs;
            part.bricks =
                inputs.bricks.Slice(first, math::Min(maxBricks, inputs.bricks.Size() - first));
            if (auto added = AddVolumeLightmapSamplesPass(graph, cache, shaders, opened, part);
                !added) {
                return added;
            }
        }

        return Result<void>::Success();
    }

    auto pipeline = cache.FindOrCreate(PipelineRequestFor(shaders, opened, inputs));
    if (!pipeline) {
        Log::Error(LogRenderer,
                   "Renderer volume lightmap samples pipeline could not be created: {Error}",
                   ErrorCodeName(pipeline.Error()));
        return Result<void>::Failure(pipeline.Error());
    }

    const Span<const uint32> words(reinterpret_cast<const uint32*>(inputs.bricks.Data()),
                                   inputs.bricks.Size() * VolumeLightmapSampleBrickWords);
    auto bricks = UploadUintBuffer(graph, words, "VolumeLightmapSampleBricks");
    if (!bricks) {
        return Result<void>::Failure(bricks.Error());
    }

    auto* parameters = graph.AllocateParameters<VolumeLightmapSamplesParameters>();
    if (parameters == nullptr) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    parameters->volumeLightmapSampleBricks.view = bricks.Value();
    parameters->volumeLightmapConstants.view = inputs.volumeConstants;
    parameters->volumeLightmapStack.texture = inputs.stack;
    parameters->volumeLightmapAmbient.texture = inputs.ambient;

    GraphColorTarget color;
    color.texture = inputs.sceneColor;
    color.load = GraphLoadAction::Load;
    GraphDepthTarget depth;
    depth.texture = inputs.sceneDepth;
    depth.depthLoad = GraphLoadAction::Load;
    depth.stencilLoad = GraphLoadAction::Load;
    GraphPassAccesses accesses(graph);
    accesses.ColorTarget(color)
        .DepthTarget(depth)
        .BufferView(bricks.Value(), graphics::ResourceAccess::SrvGraphics)
        .BufferView(inputs.volumeConstants, graphics::ResourceAccess::SrvGraphics)
        .Texture(inputs.stack, graphics::ResourceAccess::SrvGraphics)
        .Texture(inputs.ambient, graphics::ResourceAccess::SrvGraphics);
    const Vec2 viewMin(static_cast<float>(inputs.viewRectMin.x),
                       static_cast<float>(inputs.viewRectMin.y));
    const Vec2 viewSize(static_cast<float>(inputs.renderSize.x),
                        static_cast<float>(inputs.renderSize.y));
    VolumeLightmapSamplesRecord record{
        *inputs.bindings,
        opened.slotMap,
        opened.resourceMap.Get(),
        parameters,
        {},
        graphics::Viewport{viewMin.x, viewMin.y, viewSize.x, viewSize.y, 0.0f, 1.0f},
        graphics::ScissorRect{
            static_cast<uint32>(inputs.viewRectMin.x), static_cast<uint32>(inputs.viewRectMin.y),
            static_cast<uint32>(inputs.renderSize.x), static_cast<uint32>(inputs.renderSize.y)},
        pipeline.Value()};
    record.constants.volumeLightmapSampleScales = shader::ShaderFloat4{
        inputs.settings.radiusScale, inputs.settings.minScreenFraction, 0.0f, 0.0f};
    record.vertexCount =
        VolumeLightmapSampleQuadVertices * inputs.brickSize * inputs.brickSize * inputs.brickSize;
    record.instanceCount = static_cast<uint32>(inputs.bricks.Size());
    auto added = graph.AddPass(
        VolumeLightmapSamplesPassName, GraphPassKind::Raster, GraphPassFlags::None, accesses,
        [record](GraphPassContext& pass) noexcept { ExecuteVolumeLightmapSamples(pass, record); });
    return added ? Result<void>::Success() : Result<void>::Failure(added.Error());
}

} // namespace rocks::render
