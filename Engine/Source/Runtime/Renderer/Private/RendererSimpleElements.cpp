#include "RendererSimpleElements.h"

#include <Core/Diagnostics/Log.h>
#include <Graphics/ShaderBindings.h>
#include <Platform/Memory.h>
#include <RenderBase/PipelineStatePresets.h>
#include <Renderer/RendererGpu.h>
#include <Renderer/RendererLog.h>
#include <RendererShaders/RendererShaderParameters.h>
#include <RendererShaders/RendererShaderParameters.shaderparams.h>
#include <RendererShaders/RendererShaderTypes.h>

// 단순 요소 일반 경로 pass다(Docs/Design/Renderer 39.5a절 RS13a).
namespace rocks::render {

namespace {

TraceScopeName SimpleElementsPassName("Renderer.SimpleElements");
TraceScopeName EditorPrimitivesPassName("Renderer.CompositeEditorPrimitives");
TraceScopeName DebugPrimitivesPassName("Renderer.CompositeDebugPrimitives");
// 정점 속성 location(clip·색)과 색 offset이다.
constexpr uint32 SimpleElementClipLocation = 0;
constexpr uint32 SimpleElementColorLocation = 1;
constexpr uint32 SimpleElementColorOffset = 16;
// 그리기 수 상한(수집 셋 × (World 선·삼각형 + Foreground 두 번 × 선·삼각형))이다.
constexpr uint32 MaxSimpleElementDraws = RenderSimpleElementCollectionCount * 6;

// 깊이 방식이다: 시험(GreaterEqual)·쓰기, Always·쓰기.
enum class SimpleDepthMode : uint8 {
    Test,
    Always
};

struct SimpleElementDraw {
    graphics::PipelineHandle pipeline;
    uint32 firstVertex = 0;
    uint32 vertexCount = 0;
};

struct SimpleElementRecord {
    GraphBuffer vertices;
    SimpleElementDraw draws[MaxSimpleElementDraws];
    uint32 drawCount = 0;
    graphics::Viewport viewport;
    graphics::ScissorRect scissor;
};

// 합성 그리기 하나다(파이프라인, 정점 구간, 상수).
struct SimpleElementCompositeDraw {
    graphics::PipelineHandle pipeline;
    uint32 firstVertex = 0;
    uint32 vertexCount = 0;
    SimpleElementCompositeConstants constants;
};

// 합성 그리기 상한(깊이 그룹 둘 × 선·삼각형)이다.
constexpr uint32 MaxSimpleElementCompositeDraws = RenderDepthGroupCount * 2;

struct SimpleElementCompositeRecord {
    GraphBuffer vertices;
    GraphTexture sceneDepth;
    uint32 depthSlot = 0;
    SimpleElementCompositeDraw draws[MaxSimpleElementCompositeDraws];
    uint32 drawCount = 0;
    graphics::Viewport viewport;
    graphics::ScissorRect scissor;
};

} // namespace

Result<void> AddSimpleElementPass(RenderGraph& graph, PipelineCache& cache, ShaderSet& shaders,
                                  const SimpleElementPassInputs& inputs) noexcept {
    if (inputs.vertices == nullptr) {
        return Result<void>::Success();
    }

    bool any = false;
    for (uint32 collection = 0; collection < RenderSimpleElementCollectionCount; ++collection) {
        if ((inputs.collectionMask & (1u << collection)) == 0) {
            continue;
        }

        for (const SimpleElementBatch& batch : inputs.vertices->batches[collection]) {
            any = any || !batch.lines.IsEmpty() || !batch.triangles.IsEmpty();
        }
    }

    if (!any) {
        return Result<void>::Success();
    }

    auto vertex = shaders.FindEntry(SimpleElementVertexType.hash, shader::NoVertexInputType, 0);
    auto pixel = shaders.FindEntry(SimpleElementPixelType.hash, shader::NoVertexInputType,
                                   SimpleElementLinearOutputPermutation);
    if (!vertex || !pixel) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    graphics::VertexAttribute attributes[2];
    attributes[0].location = SimpleElementClipLocation;
    attributes[0].format = graphics::VertexFormat::Float4;
    attributes[0].offset = 0;
    attributes[1].location = SimpleElementColorLocation;
    attributes[1].format = graphics::VertexFormat::UByte4Unorm;
    attributes[1].offset = SimpleElementColorOffset;
    graphics::VertexStream stream;
    stream.stride = SimpleElementVertexStride;
    const auto pipelineFor = [&](graphics::PrimitiveTopology topology,
                                 SimpleDepthMode mode) noexcept {
        GraphicsPipelineRequest request;
        request.set = &shaders;
        request.vertexEntry = vertex.Value();
        request.pixelEntry = pixel.Value();
        request.state.layout.attributes = Span<const graphics::VertexAttribute>(attributes, 2);
        request.state.layout.streams = Span<const graphics::VertexStream>(&stream, 1);
        request.state.topology = topology;
        request.state.colorTargetCount = 1;
        request.state.colorFormats[0] = RendererSceneColorFormat;
        request.state.depthFormat = inputs.depthFormat;
        request.state.depthStencil = DepthReadWrite();
        if (mode == SimpleDepthMode::Always) {
            request.state.depthStencil.depthCompare = graphics::CompareFunction::Always;
        }

        request.state.sampleCount = inputs.sampleCount;
        return cache.FindOrCreate(request);
    };

    // 정점을 그리기 순(World → Foreground Always → Foreground 시험)으로 한 버퍼에 잇는다.
    auto record = graph.Arena().TryNew<SimpleElementRecord>();
    if (!record) {
        return Result<void>::Failure(record.Error());
    }

    const uint32 total = inputs.vertices->VertexCount();
    // Foreground는 두 번 그리므로 정점은 한 번만 싣고 그리기 둘이 같은 구간을 쓴다.
    auto bytes =
        graph.Arena().TryNewArray<uint8>(static_cast<usize>(total) * SimpleElementVertexStride);
    if (!bytes) {
        return Result<void>::Failure(bytes.Error());
    }

    uint32 cursor = 0;
    const auto append = [&](const Array<SimpleElementVertex>& list) noexcept -> uint32 {
        const uint32 first = cursor;
        platform::MemoryCopy(bytes.Value().Data() +
                                 static_cast<usize>(cursor) * SimpleElementVertexStride,
                             list.Data(), list.Size() * sizeof(SimpleElementVertex));
        cursor += static_cast<uint32>(list.Size());
        return first;
    };
    struct Range {
        uint32 first = 0;
        uint32 count = 0;
    };
    Range lines[RenderSimpleElementCollectionCount][RenderDepthGroupCount];
    Range triangles[RenderSimpleElementCollectionCount][RenderDepthGroupCount];
    for (uint32 collection = 0; collection < RenderSimpleElementCollectionCount; ++collection) {
        for (uint32 group = 0; group < RenderDepthGroupCount; ++group) {
            const SimpleElementBatch& batch = inputs.vertices->batches[collection][group];
            lines[collection][group] = {append(batch.lines),
                                        static_cast<uint32>(batch.lines.Size())};
            triangles[collection][group] = {append(batch.triangles),
                                            static_cast<uint32>(batch.triangles.Size())};
        }
    }

    const auto addDraw = [&](const Range& range, graphics::PrimitiveTopology topology,
                             SimpleDepthMode mode) noexcept -> Result<void> {
        if (range.count == 0) {
            return Result<void>::Success();
        }

        auto pipeline = pipelineFor(topology, mode);
        if (!pipeline) {
            return Result<void>::Failure(pipeline.Error());
        }

        record.Value()->draws[record.Value()->drawCount++] =
            SimpleElementDraw{pipeline.Value(), range.first, range.count};
        return Result<void>::Success();
    };
    const uint32 world = static_cast<uint32>(RenderDepthGroup::World);
    const uint32 foreground = static_cast<uint32>(RenderDepthGroup::Foreground);
    const SimpleDepthMode modes[3] = {SimpleDepthMode::Test, SimpleDepthMode::Always,
                                      SimpleDepthMode::Test};
    const uint32 groups[3] = {world, foreground, foreground};
    for (uint32 step = 0; step < 3; ++step) {
        for (uint32 collection = 0; collection < RenderSimpleElementCollectionCount; ++collection) {
            if ((inputs.collectionMask & (1u << collection)) == 0) {
                continue;
            }

            if (auto added = addDraw(lines[collection][groups[step]],
                                     graphics::PrimitiveTopology::LineList, modes[step]);
                !added) {
                return added;
            }

            if (auto added = addDraw(triangles[collection][groups[step]],
                                     graphics::PrimitiveTopology::TriangleList, modes[step]);
                !added) {
                return added;
            }
        }
    }

    graphics::BufferDesc desc;
    desc.size = static_cast<uint64>(total) * SimpleElementVertexStride;
    desc.usage = graphics::BufferUsage::Vertex;
    auto buffer = graph.CreateBuffer(desc, "SimpleElementVertices");
    if (!buffer) {
        return Result<void>::Failure(buffer.Error());
    }

    if (auto uploaded = graph.UploadBuffer(
            buffer.Value(), Span<const uint8>(bytes.Value().Data(), bytes.Value().Size()));
        !uploaded) {
        return uploaded;
    }

    SimpleElementRecord& data = *record.Value();
    data.vertices = buffer.Value();
    data.viewport = graphics::Viewport{static_cast<float>(inputs.viewRectMin.x),
                                       static_cast<float>(inputs.viewRectMin.y),
                                       static_cast<float>(inputs.renderSize.x),
                                       static_cast<float>(inputs.renderSize.y),
                                       0.0f,
                                       1.0f};
    data.scissor = graphics::ScissorRect{
        static_cast<uint32>(inputs.viewRectMin.x), static_cast<uint32>(inputs.viewRectMin.y),
        static_cast<uint32>(inputs.renderSize.x), static_cast<uint32>(inputs.renderSize.y)};
    GraphColorTarget color;
    color.texture = inputs.sceneColor;
    color.load = GraphLoadAction::Load;
    GraphDepthTarget depth;
    depth.texture = inputs.depth;
    depth.depthLoad = GraphLoadAction::Load;
    depth.stencilLoad = GraphLoadAction::Load;
    GraphPassAccesses accesses(graph);
    accesses.ColorTarget(color).DepthTarget(depth).Buffer(buffer.Value(),
                                                          graphics::ResourceAccess::VertexOrIndex);
    const SimpleElementRecord* captured = record.Value();
    auto added = graph.AddPass(
        SimpleElementsPassName, GraphPassKind::Raster, GraphPassFlags::None, accesses,
        [captured](GraphPassContext& pass) noexcept {
            graphics::CommandContext& commands = pass.Commands();
            commands.SetViewport(captured->viewport);
            commands.SetScissor(captured->scissor);
            const graphics::VertexBufferBinding binding{pass.Buffer(captured->vertices), 0};
            for (uint32 index = 0; index < captured->drawCount; ++index) {
                const SimpleElementDraw& draw = captured->draws[index];
                commands.SetPipeline(draw.pipeline);
                commands.SetVertexBuffers(0,
                                          Span<const graphics::VertexBufferBinding>(&binding, 1));
                commands.Draw(draw.vertexCount, 1, draw.firstVertex);
            }
        });
    return added ? Result<void>::Success() : Result<void>::Failure(added.Error());
}

Result<bool> AddSimpleElementComposite(RenderGraph& graph, PipelineCache& cache, ShaderSet& shaders,
                                       const SimpleElementCompositeInputs& inputs) noexcept {
    if (inputs.vertices == nullptr) {
        return Result<bool>::Success(false);
    }

    const uint32 collection = static_cast<uint32>(inputs.collection);
    const SimpleElementBatch* batches = inputs.vertices->batches[collection];
    usize total = 0;
    for (uint32 group = 0; group < RenderDepthGroupCount; ++group) {
        total += batches[group].lines.Size() + batches[group].triangles.Size();
    }

    if (total == 0) {
        return Result<bool>::Success(false);
    }

    auto vertex = shaders.FindEntry(SimpleElementVertexType.hash, shader::NoVertexInputType, 0);
    auto pixel =
        shaders.FindEntry(SimpleElementCompositePixelType.hash, shader::NoVertexInputType, 0);
    if (!vertex || !pixel) {
        return Result<bool>::Failure(ErrorCode::NotFound);
    }

    const shader::ShaderBindingLayout* layout = shaders.BindingLayout(pixel.Value());
    auto depthSlot = layout != nullptr
                         ? graphics::FindTextureSlot(*layout, SimpleElementSceneDepthName)
                         : Result<uint32>::Failure(ErrorCode::NotFound);
    if (!depthSlot) {
        return Result<bool>::Failure(ErrorCode::NotFound);
    }

    graphics::VertexAttribute attributes[2];
    attributes[0].location = SimpleElementClipLocation;
    attributes[0].format = graphics::VertexFormat::Float4;
    attributes[0].offset = 0;
    attributes[1].location = SimpleElementColorLocation;
    attributes[1].format = graphics::VertexFormat::UByte4Unorm;
    attributes[1].offset = SimpleElementColorOffset;
    graphics::VertexStream stream;
    stream.stride = SimpleElementVertexStride;
    auto record = graph.Arena().TryNew<SimpleElementCompositeRecord>();
    auto bytes = graph.Arena().TryNewArray<uint8>(total * SimpleElementVertexStride);
    if (!record || !bytes) {
        return Result<bool>::Failure(ErrorCode::OutOfMemory);
    }

    SimpleElementCompositeRecord& data = *record.Value();
    uint32 cursor = 0;
    for (uint32 group = 0; group < RenderDepthGroupCount; ++group) {
        const bool world = group == static_cast<uint32>(RenderDepthGroup::World);
        const Array<SimpleElementVertex>* lists[2] = {&batches[group].lines,
                                                      &batches[group].triangles};
        const graphics::PrimitiveTopology topologies[2] = {
            graphics::PrimitiveTopology::LineList, graphics::PrimitiveTopology::TriangleList};
        for (uint32 kind = 0; kind < 2; ++kind) {
            const Array<SimpleElementVertex>& list = *lists[kind];
            if (list.IsEmpty()) {
                continue;
            }

            GraphicsPipelineRequest request;
            request.set = &shaders;
            request.vertexEntry = vertex.Value();
            request.pixelEntry = pixel.Value();
            request.state.layout.attributes = Span<const graphics::VertexAttribute>(attributes, 2);
            request.state.layout.streams = Span<const graphics::VertexStream>(&stream, 1);
            request.state.topology = topologies[kind];
            request.state.colorTargetCount = 1;
            request.state.colorFormats[0] = RendererDisplayFormat;
            request.state.drawConstantBytes = sizeof(SimpleElementCompositeConstants);
            auto pipeline = cache.FindOrCreate(request);
            if (!pipeline) {
                return Result<bool>::Failure(pipeline.Error());
            }

            platform::MemoryCopy(bytes.Value().Data() +
                                     static_cast<usize>(cursor) * SimpleElementVertexStride,
                                 list.Data(), list.Size() * sizeof(SimpleElementVertex));
            SimpleElementCompositeDraw& draw = data.draws[data.drawCount++];
            draw.pipeline = pipeline.Value();
            draw.firstVertex = cursor;
            draw.vertexCount = static_cast<uint32>(list.Size());
            draw.constants.outputRect = {inputs.outputRectMin.x, inputs.outputRectMin.y,
                                         inputs.outputSize.x, inputs.outputSize.y};
            draw.constants.sceneRect = {inputs.viewRectMin.x, inputs.viewRectMin.y,
                                        inputs.renderSize.x, inputs.renderSize.y};
            draw.constants.flags = {world ? 1u : 0u, inputs.occludedDither ? 1u : 0u, 0u, 0u};
            cursor += static_cast<uint32>(list.Size());
        }
    }

    graphics::BufferDesc desc;
    desc.size = static_cast<uint64>(total) * SimpleElementVertexStride;
    desc.usage = graphics::BufferUsage::Vertex;
    auto buffer = graph.CreateBuffer(desc, "SimpleElementCompositeVertices");
    if (!buffer) {
        return Result<bool>::Failure(buffer.Error());
    }

    if (auto uploaded = graph.UploadBuffer(
            buffer.Value(), Span<const uint8>(bytes.Value().Data(), bytes.Value().Size()));
        !uploaded) {
        return Result<bool>::Failure(uploaded.Error());
    }

    data.vertices = buffer.Value();
    data.sceneDepth = inputs.sceneDepth;
    data.depthSlot = depthSlot.Value();
    data.viewport = graphics::Viewport{static_cast<float>(inputs.outputRectMin.x),
                                       static_cast<float>(inputs.outputRectMin.y),
                                       static_cast<float>(inputs.outputSize.x),
                                       static_cast<float>(inputs.outputSize.y),
                                       0.0f,
                                       1.0f};
    data.scissor = graphics::ScissorRect{
        static_cast<uint32>(inputs.outputRectMin.x), static_cast<uint32>(inputs.outputRectMin.y),
        static_cast<uint32>(inputs.outputSize.x), static_cast<uint32>(inputs.outputSize.y)};
    GraphPassAccesses accesses(graph);
    if (!inputs.swapChain.IsNull()) {
        accesses.SwapChainTarget(inputs.swapChain, GraphLoadAction::Load);
    } else {
        GraphColorTarget color;
        color.texture = inputs.outputTexture;
        color.load = GraphLoadAction::Load;
        accesses.ColorTarget(color);
    }

    accesses.Texture(inputs.sceneDepth, graphics::ResourceAccess::SrvGraphics)
        .Buffer(buffer.Value(), graphics::ResourceAccess::VertexOrIndex);
    const SimpleElementCompositeRecord* captured = record.Value();
    auto added = graph.AddPass(
        inputs.occludedDither ? EditorPrimitivesPassName : DebugPrimitivesPassName,
        GraphPassKind::Raster, GraphPassFlags::None, accesses,
        [captured](GraphPassContext& pass) noexcept {
            graphics::CommandContext& commands = pass.Commands();
            commands.SetViewport(captured->viewport);
            commands.SetScissor(captured->scissor);
            const graphics::VertexBufferBinding binding{pass.Buffer(captured->vertices), 0};
            for (uint32 index = 0; index < captured->drawCount; ++index) {
                const SimpleElementCompositeDraw& draw = captured->draws[index];
                commands.SetPipeline(draw.pipeline);
                commands.SetTexture(graphics::ShaderStage::Pixel, captured->depthSlot,
                                    pass.Texture(captured->sceneDepth));
                if (!commands.SetDrawConstants(graphics::DrawConstantBytes(draw.constants))) {
                    Log::Error(LogRenderer, "Renderer simple element composite constants could "
                                            "not be set; the draw is skipped");
                    continue;
                }

                commands.SetVertexBuffers(0,
                                          Span<const graphics::VertexBufferBinding>(&binding, 1));
                commands.Draw(draw.vertexCount, 1, draw.firstVertex);
            }
        });
    if (!added) {
        return Result<bool>::Failure(added.Error());
    }

    return Result<bool>::Success(true);
}

} // namespace rocks::render
