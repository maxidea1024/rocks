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
TraceScopeName HitProxyElementsPassName("Renderer.EditorHitProxyElements");
TraceScopeName EditorPrimitivesPassName("Renderer.CompositeEditorPrimitives");
TraceScopeName DebugPrimitivesPassName("Renderer.CompositeDebugPrimitives");
// 정점 속성 location(clip·색·texcoord)과 수다(offset은 SimpleElementVertices.h).
constexpr uint32 SimpleElementClipLocation = 0;
constexpr uint32 SimpleElementColorLocation = 1;
constexpr uint32 SimpleElementTexcoordLocation = 2;
constexpr uint32 SimpleElementAttributeCount = 3;
// 텍스처 없는 그리기 수 상한(수집 셋 × (World 선·삼각형 + Foreground 두 번 × 선·삼각형))이다.
// sprite run 그리기는 그 위에 더한다.
constexpr uint32 MaxSimpleElementUntexturedDraws = RenderSimpleElementCollectionCount * 6;

// 깊이 방식이다: 시험(GreaterEqual)·쓰기, Always·쓰기.
enum class SimpleDepthMode : uint8 {
    Test,
    Always
};

// 그리기 하나다(파이프라인, 정점 구간, sprite면 텍스처).
struct SimpleElementDraw {
    graphics::PipelineHandle pipeline;
    uint32 firstVertex = 0;
    uint32 vertexCount = 0;
    bool textured = false;
    GraphTexture texture;
};

// sprite 텍스처·샘플러 묶음 slot이다(sprite 퍼뮤테이션 PS의 binding layout).
struct SimpleSpriteSlots {
    uint32 texture = 0;
    uint32 sampler = 0;
};

struct SimpleElementRecord {
    GraphBuffer vertices;
    Span<SimpleElementDraw> draws;
    uint32 drawCount = 0;
    SimpleSpriteSlots sprite;
    graphics::Viewport viewport;
    graphics::ScissorRect scissor;
};

// 합성 그리기 하나다(파이프라인, 정점 구간, 상수, sprite면 텍스처).
struct SimpleElementCompositeDraw {
    graphics::PipelineHandle pipeline;
    uint32 firstVertex = 0;
    uint32 vertexCount = 0;
    SimpleElementCompositeConstants constants;
    bool textured = false;
    GraphTexture texture;
};

// 텍스처 없는 합성 그리기 상한(깊이 그룹 둘 × 선·삼각형)이다. sprite run 그리기는 그 위에 더한다.
constexpr uint32 MaxSimpleElementCompositeUntexturedDraws = RenderDepthGroupCount * 2;

struct SimpleElementCompositeRecord {
    GraphBuffer vertices;
    GraphTexture sceneDepth;
    uint32 depthSlot = 0;
    uint32 texturedDepthSlot = 0;
    SimpleSpriteSlots sprite;
    Span<SimpleElementCompositeDraw> draws;
    uint32 drawCount = 0;
    graphics::Viewport viewport;
    graphics::ScissorRect scissor;
};

// sprite 샘플러다(linear clamp — 39.5c절 RS13c, UE TStaticSamplerState<SF_Bilinear>).
graphics::SamplerDesc SimpleSpriteSamplerDesc() noexcept {
    graphics::SamplerDesc desc;
    desc.filter = graphics::Filter::Bilinear;
    desc.addressU = graphics::AddressMode::Clamp;
    desc.addressV = graphics::AddressMode::Clamp;
    desc.addressW = graphics::AddressMode::Clamp;
    desc.maxAnisotropy = 1;
    return desc;
}

void FillSimpleElementLayout(graphics::VertexAttribute (&attributes)[SimpleElementAttributeCount],
                             graphics::VertexStream& stream) noexcept {
    attributes[0].location = SimpleElementClipLocation;
    attributes[0].format = graphics::VertexFormat::Float4;
    attributes[0].offset = 0;
    attributes[1].location = SimpleElementColorLocation;
    attributes[1].format = graphics::VertexFormat::UByte4Unorm;
    attributes[1].offset = SimpleElementColorOffset;
    attributes[2].location = SimpleElementTexcoordLocation;
    attributes[2].format = graphics::VertexFormat::Float4;
    attributes[2].offset = SimpleElementTexcoordOffset;
    stream.stride = SimpleElementVertexStride;
}

bool HasSimpleElementTextureSource(const SimpleElementTextureSource& source) noexcept {
    return source.device != nullptr && source.handles != nullptr && source.imported != nullptr &&
           source.failedReported != nullptr;
}

// sprite 묶음 slot을 찾는다. 없으면 NotFound다(옛 쿠킹 — 호출자가 Error 한 번).
Result<SimpleSpriteSlots> FindSimpleSpriteSlots(ShaderSet& shaders, uint32 pixel) noexcept {
    const shader::ShaderBindingLayout* layout = shaders.BindingLayout(pixel);
    if (layout == nullptr) {
        return Result<SimpleSpriteSlots>::Failure(ErrorCode::NotFound);
    }

    auto texture = graphics::FindTextureSlot(*layout, SimpleElementTextureName);
    auto sampler = graphics::FindSamplerSlot(*layout, SimpleElementTextureSamplerName);
    if (!texture || !sampler) {
        return Result<SimpleSpriteSlots>::Failure(ErrorCode::NotFound);
    }

    return Result<SimpleSpriteSlots>::Success(SimpleSpriteSlots{texture.Value(), sampler.Value()});
}

// pass가 읽기로 선언한 sprite 텍스처다(run 수만큼 graph arena에 잡는다).
struct SimpleSpriteDeclared {
    Span<GraphTexture> items;
    usize count = 0;
};

// sprite run 텍스처를 푼다(39.5c절 RS13c). Ready면 import하고 declared에 없으면 pass 읽기로 선언해
// 참이다. 아직 Ready가 아니면 거짓(이번 프레임 그리지 않음)이고, 실패한 텍스처와 이 pass가 그리는
// 대상(output) 자신은 Warning 한 번 뒤 거짓이다. 오류: import·할당 실패.
Result<bool> ResolveSimpleSpriteTexture(RenderGraph& graph,
                                        const SimpleElementTextureSource& source,
                                        RenderTextureRef texture, GraphTexture output,
                                        GraphPassAccesses& accesses, SimpleSpriteDeclared& declared,
                                        GraphTexture& out) noexcept {
    const RenderHandle handle{texture.slot};
    auto state = source.handles->State(handle);
    if (state && state.Value() == RenderResourceState::Pending) {
        return Result<bool>::Success(false);
    }

    if (!state || state.Value() != RenderResourceState::Ready) {
        for (const RenderTextureRef& reported : *source.failedReported) {
            if (reported == texture) {
                return Result<bool>::Success(false);
            }
        }

        (void)source.failedReported->TryPushBack(texture);
        Log::Warning(LogRenderer, "A simple element sprite texture is not a ready texture "
                                  "(failed, retired or unknown); its sprites are not drawn");
        return Result<bool>::Success(false);
    }

    auto imported =
        ImportTextureOnce(*source.device, *source.handles, graph, *source.imported, handle);
    if (!imported) {
        return Result<bool>::Failure(imported.Error());
    }

    if (imported.Value() == output) {
        for (const RenderTextureRef& reported : *source.failedReported) {
            if (reported == texture) {
                return Result<bool>::Success(false);
            }
        }

        (void)source.failedReported->TryPushBack(texture);
        Log::Warning(LogRenderer, "A simple element sprite texture is the render target that its "
                                  "view is drawn to; its sprites are not drawn there");
        return Result<bool>::Success(false);
    }

    bool seen = false;
    for (usize index = 0; index < declared.count; ++index) {
        seen = seen || declared.items[index] == imported.Value();
    }

    if (!seen) {
        if (declared.count >= declared.items.Size()) {
            return Result<bool>::Failure(ErrorCode::CapacityExceeded);
        }

        declared.items[declared.count++] = imported.Value();
        accesses.Texture(imported.Value(), graphics::ResourceAccess::SrvGraphics);
    }

    out = imported.Value();
    return Result<bool>::Success(true);
}

// 수집들의 sprite run 수다.
usize SimpleSpriteRunCount(const SimpleElementViewVertices& vertices,
                           uint32 collectionMask) noexcept {
    usize count = 0;
    for (uint32 collection = 0; collection < RenderSimpleElementCollectionCount; ++collection) {
        if ((collectionMask & (1u << collection)) == 0) {
            continue;
        }

        for (const SimpleElementBatch& batch : vertices.batches[collection]) {
            count += batch.spriteRuns.Size();
        }
    }

    return count;
}

// sprite run을 그리기 전에 묶는다. 묶기가 실패하면 Error 뒤 거짓(그 그리기를 건너뜀)이다.
bool BindSimpleSprite(GraphPassContext& pass, const SimpleSpriteSlots& slots,
                      GraphTexture texture) noexcept {
    graphics::CommandContext& commands = pass.Commands();
    const graphics::SamplerDesc sampler = SimpleSpriteSamplerDesc();
    commands.SetTexture(graphics::ShaderStage::Pixel, slots.texture, pass.Texture(texture));
    if (!commands.SetSampler(graphics::ShaderStage::Pixel, slots.sampler, &sampler)) {
        Log::Error(LogRenderer, "Renderer simple element sprite sampler could not be set; the "
                                "sprite draw is skipped");
        return false;
    }

    return true;
}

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
            any = any || !batch.lines.IsEmpty() || !batch.triangles.IsEmpty() ||
                  !batch.spriteRuns.IsEmpty();
        }
    }

    if (!any) {
        return Result<void>::Success();
    }

    // 장면 색은 선형 출력, hit proxy는 id byte 그대로다(49.8절 SP-RN2c).
    const uint32 output = inputs.hitProxy ? SimpleElementHitProxyPermutationBit
                                          : SimpleElementLinearOutputPermutation;
    auto vertex = shaders.FindEntry(SimpleElementVertexType.hash, shader::NoVertexInputType, 0);
    auto pixel = shaders.FindEntry(SimpleElementPixelType.hash, shader::NoVertexInputType, output);
    auto texturedPixel = shaders.FindEntry(SimpleElementPixelType.hash, shader::NoVertexInputType,
                                           output | SimpleElementTexturedPermutationBit);
    if (!vertex || !pixel || !texturedPixel) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    auto spriteSlots = FindSimpleSpriteSlots(shaders, texturedPixel.Value());
    if (!spriteSlots) {
        return Result<void>::Failure(spriteSlots.Error());
    }

    graphics::VertexAttribute attributes[SimpleElementAttributeCount];
    graphics::VertexStream stream;
    FillSimpleElementLayout(attributes, stream);
    const auto pipelineFor = [&](graphics::PrimitiveTopology topology, SimpleDepthMode mode,
                                 bool textured) noexcept {
        GraphicsPipelineRequest request;
        request.set = &shaders;
        request.vertexEntry = vertex.Value();
        request.pixelEntry = textured ? texturedPixel.Value() : pixel.Value();
        request.state.layout.attributes =
            Span<const graphics::VertexAttribute>(attributes, SimpleElementAttributeCount);
        request.state.layout.streams = Span<const graphics::VertexStream>(&stream, 1);
        request.state.topology = topology;
        request.state.colorTargetCount = 1;
        request.state.colorFormats[0] =
            inputs.hitProxy ? graphics::PixelFormat::RGBA8Unorm : RendererSceneColorFormat;
        request.state.depthFormat = inputs.depthFormat;
        request.state.depthStencil = DepthReadWrite();
        if (mode == SimpleDepthMode::Always) {
            request.state.depthStencil.depthCompare = graphics::CompareFunction::Always;
        }

        request.state.sampleCount = inputs.sampleCount;
        return cache.FindOrCreate(request);
    };

    // 정점을 그리기 순(World → Foreground Always → Foreground 시험)으로 한 버퍼에 잇는다.
    const bool spritesDrawable = HasSimpleElementTextureSource(inputs.textures);
    const usize runCount =
        spritesDrawable ? SimpleSpriteRunCount(*inputs.vertices, inputs.collectionMask) : 0;
    auto record = graph.Arena().TryNew<SimpleElementRecord>();
    if (!record) {
        return Result<void>::Failure(record.Error());
    }

    // sprite run은 Foreground에서 두 번 그린다(그 묶음의 선·삼각형과 같다).
    auto drawStorage = graph.Arena().TryNewArray<SimpleElementDraw>(
        MaxSimpleElementUntexturedDraws + runCount * 2);
    if (!drawStorage) {
        return Result<void>::Failure(drawStorage.Error());
    }

    record.Value()->draws = drawStorage.Value();
    record.Value()->sprite = spriteSlots.Value();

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
    Range sprites[RenderSimpleElementCollectionCount][RenderDepthGroupCount];
    for (uint32 collection = 0; collection < RenderSimpleElementCollectionCount; ++collection) {
        for (uint32 group = 0; group < RenderDepthGroupCount; ++group) {
            const SimpleElementBatch& batch = inputs.vertices->batches[collection][group];
            lines[collection][group] = {append(batch.lines),
                                        static_cast<uint32>(batch.lines.Size())};
            triangles[collection][group] = {append(batch.triangles),
                                            static_cast<uint32>(batch.triangles.Size())};
            sprites[collection][group] = {append(batch.sprites),
                                          static_cast<uint32>(batch.sprites.Size())};
        }
    }

    GraphPassAccesses accesses(graph);
    auto declaredStorage = graph.Arena().TryNewArray<GraphTexture>(runCount);
    if (!declaredStorage) {
        return Result<void>::Failure(declaredStorage.Error());
    }

    SimpleSpriteDeclared declared{declaredStorage.Value(), 0};
    const auto addDraw = [&](const Range& range, graphics::PrimitiveTopology topology,
                             SimpleDepthMode mode) noexcept -> Result<void> {
        if (range.count == 0) {
            return Result<void>::Success();
        }

        auto pipeline = pipelineFor(topology, mode, false);
        if (!pipeline) {
            return Result<void>::Failure(pipeline.Error());
        }

        record.Value()->draws[record.Value()->drawCount++] =
            SimpleElementDraw{pipeline.Value(), range.first, range.count, false, GraphTexture{}};
        return Result<void>::Success();
    };
    // sprite run마다 그리기 하나다(텍스처가 Ready가 아니면 그리지 않는다 — 39.5c절 RS13c).
    const auto addSprites = [&](const SimpleElementBatch& batch, const Range& range,
                                SimpleDepthMode mode) noexcept -> Result<void> {
        if (!spritesDrawable || batch.spriteRuns.IsEmpty()) {
            return Result<void>::Success();
        }

        auto pipeline = pipelineFor(graphics::PrimitiveTopology::TriangleList, mode, true);
        if (!pipeline) {
            return Result<void>::Failure(pipeline.Error());
        }

        for (const SimpleSpriteRun& run : batch.spriteRuns) {
            GraphTexture texture{};
            auto resolved =
                ResolveSimpleSpriteTexture(graph, inputs.textures, run.texture, inputs.sceneColor,
                                           accesses, declared, texture);
            if (!resolved) {
                return Result<void>::Failure(resolved.Error());
            }

            if (resolved.Value()) {
                record.Value()->draws[record.Value()->drawCount++] =
                    SimpleElementDraw{pipeline.Value(), range.first + run.firstVertex,
                                      run.vertexCount, true, texture};
            }
        }

        return Result<void>::Success();
    };
    const uint32 world = static_cast<uint32>(RenderDepthGroup::World);
    const uint32 foreground = static_cast<uint32>(RenderDepthGroup::Foreground);
    const SimpleDepthMode modes[3] = {SimpleDepthMode::Test, SimpleDepthMode::Always,
                                      SimpleDepthMode::Test};
    const uint32 groups[3] = {world, foreground, foreground};
    for (uint32 step = 0; step < 3; ++step) {
        // hit proxy pass는 UE 수집기 단순 요소처럼 Foreground도 깊이 시험만 한다
        // (SceneHitProxyRendering.cpp:478–482 — 덮어 그리기는 view의 Top 요소만이다, 49.8절 2).
        if (inputs.hitProxy && modes[step] == SimpleDepthMode::Always) {
            continue;
        }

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

            if (auto added = addSprites(inputs.vertices->batches[collection][groups[step]],
                                        sprites[collection][groups[step]], modes[step]);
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
    accesses.ColorTarget(color).DepthTarget(depth).Buffer(buffer.Value(),
                                                          graphics::ResourceAccess::VertexOrIndex);
    const SimpleElementRecord* captured = record.Value();
    auto added = graph.AddPass(
        inputs.hitProxy ? HitProxyElementsPassName : SimpleElementsPassName, GraphPassKind::Raster,
        GraphPassFlags::None, accesses, [captured](GraphPassContext& pass) noexcept {
            graphics::CommandContext& commands = pass.Commands();
            commands.SetViewport(captured->viewport);
            commands.SetScissor(captured->scissor);
            const graphics::VertexBufferBinding binding{pass.Buffer(captured->vertices), 0};
            for (uint32 index = 0; index < captured->drawCount; ++index) {
                const SimpleElementDraw& draw = captured->draws[index];
                commands.SetPipeline(draw.pipeline);
                if (draw.textured && !BindSimpleSprite(pass, captured->sprite, draw.texture)) {
                    continue;
                }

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
    const bool spritesDrawable = HasSimpleElementTextureSource(inputs.textures);
    usize total = 0;
    usize runCount = 0;
    for (uint32 group = 0; group < RenderDepthGroupCount; ++group) {
        total += batches[group].lines.Size() + batches[group].triangles.Size();
        if (spritesDrawable) {
            total += batches[group].sprites.Size();
            runCount += batches[group].spriteRuns.Size();
        }
    }

    if (total == 0) {
        return Result<bool>::Success(false);
    }

    auto vertex = shaders.FindEntry(SimpleElementVertexType.hash, shader::NoVertexInputType, 0);
    auto pixel =
        shaders.FindEntry(SimpleElementCompositePixelType.hash, shader::NoVertexInputType, 0);
    auto texturedPixel =
        shaders.FindEntry(SimpleElementCompositePixelType.hash, shader::NoVertexInputType,
                          SimpleElementCompositeTexturedPermutation);
    if (!vertex || !pixel || !texturedPixel) {
        return Result<bool>::Failure(ErrorCode::NotFound);
    }

    const shader::ShaderBindingLayout* layout = shaders.BindingLayout(pixel.Value());
    const shader::ShaderBindingLayout* texturedLayout =
        shaders.BindingLayout(texturedPixel.Value());
    auto depthSlot = layout != nullptr
                         ? graphics::FindTextureSlot(*layout, SimpleElementSceneDepthName)
                         : Result<uint32>::Failure(ErrorCode::NotFound);
    auto texturedDepthSlot =
        texturedLayout != nullptr
            ? graphics::FindTextureSlot(*texturedLayout, SimpleElementSceneDepthName)
            : Result<uint32>::Failure(ErrorCode::NotFound);
    auto spriteSlots = FindSimpleSpriteSlots(shaders, texturedPixel.Value());
    if (!depthSlot || !texturedDepthSlot || !spriteSlots) {
        return Result<bool>::Failure(ErrorCode::NotFound);
    }

    graphics::VertexAttribute attributes[SimpleElementAttributeCount];
    graphics::VertexStream stream;
    FillSimpleElementLayout(attributes, stream);
    auto record = graph.Arena().TryNew<SimpleElementCompositeRecord>();
    auto bytes = graph.Arena().TryNewArray<uint8>(total * SimpleElementVertexStride);
    auto drawStorage = graph.Arena().TryNewArray<SimpleElementCompositeDraw>(
        MaxSimpleElementCompositeUntexturedDraws + runCount);
    if (!record || !bytes || !drawStorage) {
        return Result<bool>::Failure(ErrorCode::OutOfMemory);
    }

    SimpleElementCompositeRecord& data = *record.Value();
    data.draws = drawStorage.Value();
    data.sprite = spriteSlots.Value();
    GraphPassAccesses accesses(graph);
    auto declaredStorage = graph.Arena().TryNewArray<GraphTexture>(runCount);
    if (!declaredStorage) {
        return Result<bool>::Failure(declaredStorage.Error());
    }

    SimpleSpriteDeclared declared{declaredStorage.Value(), 0};
    const auto pipelineFor = [&](graphics::PrimitiveTopology topology, bool textured) noexcept {
        GraphicsPipelineRequest request;
        request.set = &shaders;
        request.vertexEntry = vertex.Value();
        request.pixelEntry = textured ? texturedPixel.Value() : pixel.Value();
        request.state.layout.attributes =
            Span<const graphics::VertexAttribute>(attributes, SimpleElementAttributeCount);
        request.state.layout.streams = Span<const graphics::VertexStream>(&stream, 1);
        request.state.topology = topology;
        request.state.colorTargetCount = 1;
        request.state.colorFormats[0] = inputs.outputFormat;
        // 정점 알파로 섞는다(39.5b절 — 반투명 편집 선, 알파 255는 불투명과 같다).
        SetBlend(request.state, AlphaBlend());
        request.state.drawConstantBytes = sizeof(SimpleElementCompositeConstants);
        return cache.FindOrCreate(request);
    };
    uint32 cursor = 0;
    for (uint32 group = 0; group < RenderDepthGroupCount; ++group) {
        const bool world = group == static_cast<uint32>(RenderDepthGroup::World);
        SimpleElementCompositeConstants constants;
        constants.outputRect = {inputs.outputRectMin.x, inputs.outputRectMin.y, inputs.outputSize.x,
                                inputs.outputSize.y};
        constants.sceneRect = {inputs.viewRectMin.x, inputs.viewRectMin.y, inputs.renderSize.x,
                               inputs.renderSize.y};
        // 가려진 World는 늘 버리고, 장면 뒤 Foreground는 편집 합성만 어둡게 dither한다(39.5b절
        // 렌더러 개정 485 — UE는 World를 깊이 사본에 깊이 시험으로 그리고 dither는 Foreground
        // 몫이다).
        const bool depthTest = world || inputs.occludedDither;
        const bool dither = !world && inputs.occludedDither;
        constants.flags = {depthTest ? 1u : 0u, dither ? 1u : 0u, 0u, 0u};
        constants.depthJitter = {inputs.sceneDepthJitter.x, inputs.sceneDepthJitter.y, 0.0f, 0.0f};
        const Array<SimpleElementVertex>* lists[3] = {
            &batches[group].lines, &batches[group].triangles, &batches[group].sprites};
        const graphics::PrimitiveTopology topologies[3] = {
            graphics::PrimitiveTopology::LineList, graphics::PrimitiveTopology::TriangleList,
            graphics::PrimitiveTopology::TriangleList};
        for (uint32 kind = 0; kind < 3; ++kind) {
            const bool textured = kind == 2;
            const Array<SimpleElementVertex>& list = *lists[kind];
            if (list.IsEmpty() || (textured && !spritesDrawable)) {
                continue;
            }

            auto pipeline = pipelineFor(topologies[kind], textured);
            if (!pipeline) {
                return Result<bool>::Failure(pipeline.Error());
            }

            platform::MemoryCopy(bytes.Value().Data() +
                                     static_cast<usize>(cursor) * SimpleElementVertexStride,
                                 list.Data(), list.Size() * sizeof(SimpleElementVertex));
            if (!textured) {
                SimpleElementCompositeDraw& draw = data.draws[data.drawCount++];
                draw.pipeline = pipeline.Value();
                draw.firstVertex = cursor;
                draw.vertexCount = static_cast<uint32>(list.Size());
                draw.constants = constants;
            } else {
                // sprite run마다 그리기 하나다(텍스처가 Ready가 아니면 그리지 않는다 — 39.5c절
                // RS13c).
                for (const SimpleSpriteRun& run : batches[group].spriteRuns) {
                    GraphTexture texture{};
                    auto resolved = ResolveSimpleSpriteTexture(graph, inputs.textures, run.texture,
                                                               inputs.outputTexture, accesses,
                                                               declared, texture);
                    if (!resolved) {
                        return Result<bool>::Failure(resolved.Error());
                    }

                    if (!resolved.Value()) {
                        continue;
                    }

                    SimpleElementCompositeDraw& draw = data.draws[data.drawCount++];
                    draw.pipeline = pipeline.Value();
                    draw.firstVertex = cursor + run.firstVertex;
                    draw.vertexCount = run.vertexCount;
                    draw.constants = constants;
                    draw.textured = true;
                    draw.texture = texture;
                }
            }

            cursor += static_cast<uint32>(list.Size());
        }
    }

    if (data.drawCount == 0) {
        // sprite 텍스처가 모두 아직 Ready가 아니다 — 이번 프레임 pass가 없다.
        return Result<bool>::Success(false);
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
    data.texturedDepthSlot = texturedDepthSlot.Value();
    data.viewport = graphics::Viewport{static_cast<float>(inputs.outputRectMin.x),
                                       static_cast<float>(inputs.outputRectMin.y),
                                       static_cast<float>(inputs.outputSize.x),
                                       static_cast<float>(inputs.outputSize.y),
                                       0.0f,
                                       1.0f};
    data.scissor = graphics::ScissorRect{
        static_cast<uint32>(inputs.outputRectMin.x), static_cast<uint32>(inputs.outputRectMin.y),
        static_cast<uint32>(inputs.outputSize.x), static_cast<uint32>(inputs.outputSize.y)};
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
                commands.SetTexture(graphics::ShaderStage::Pixel,
                                    draw.textured ? captured->texturedDepthSlot
                                                  : captured->depthSlot,
                                    pass.Texture(captured->sceneDepth));
                if (draw.textured && !BindSimpleSprite(pass, captured->sprite, draw.texture)) {
                    continue;
                }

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
