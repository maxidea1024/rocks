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
TraceScopeName GroupDepthPassName("Renderer.SimpleElementGroupDepth");
// 그룹 깊이 형식이다(39.5f절 — reversed Z라 float 깊이, 지우는 값 0이 가장 멀다).
constexpr graphics::PixelFormat SimpleElementGroupDepthFormat = graphics::PixelFormat::D32Float;
// 정점 속성 location(clip·색·texcoord)과 수다(offset은 SimpleElementVertices.h).
constexpr uint32 SimpleElementClipLocation = 0;
constexpr uint32 SimpleElementColorLocation = 1;
constexpr uint32 SimpleElementTexcoordLocation = 2;
constexpr uint32 SimpleElementAttributeCount = 3;
// 묶음을 그리는 단계의 최대 수다(hit proxy — World, Foreground, 덮는 묶음 두 번)와 텍스처 없는
// 그리기 수 상한(수집 셋 × 단계 × 선·삼각형)이다. sprite run 그리기는 그 위에 더한다.
constexpr uint32 MaxSimpleElementSteps = 4;
constexpr uint32 MaxSimpleElementUntexturedDraws =
    RenderSimpleElementCollectionCount * MaxSimpleElementSteps * 2;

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

// 합성 PS 퍼뮤테이션 하나다(항목 번호와 묶음 slot — 그룹 깊이·sprite slot은 그 차원이 켜졌을 때만).
struct SimpleElementCompositeShader {
    uint32 pixelEntry = 0;
    uint32 sceneDepthSlot = 0;
    uint32 groupDepthSlot = 0;
    SimpleSpriteSlots sprite;
};

// 합성 그리기 하나다(파이프라인, PS, 정점 구간, 상수, sprite면 텍스처).
struct SimpleElementCompositeDraw {
    graphics::PipelineHandle pipeline;
    const SimpleElementCompositeShader* shader = nullptr;
    bool groupDepth = false;
    uint32 firstVertex = 0;
    uint32 vertexCount = 0;
    SimpleElementCompositeConstants constants;
    bool textured = false;
    GraphTexture texture;
};

// 텍스처 없는 합성 그리기 상한(깊이 그룹 둘 × 선·삼각형)이다. 그룹을 가리는 구간마다 둘(그 구간과
// 그 앞의 나머지)과 sprite run 그리기를 그 위에 더한다.
constexpr uint32 MaxSimpleElementCompositeUntexturedDraws = RenderDepthGroupCount * 2;

// 그룹 깊이 여유(39.5f절)다: 가리는 삼각형 자신은 조각 깊이의 2^-22(float 몇 단계), 얹는 요소는
// 보이는 폭의 이 비율이다.
constexpr float SimpleElementOccluderMargin = 1.0f / 4194304.0f;
constexpr double SimpleElementOverlayWidthRatio = 1.0 / 500.0;

struct SimpleElementCompositeRecord {
    GraphBuffer vertices;
    GraphTexture sceneDepth;
    GraphTexture groupDepth;
    // [그룹 깊이][sprite]다. 그룹 깊이 줄은 그룹을 가리는 삼각형이 있을 때만 채운다.
    SimpleElementCompositeShader shaders[2][2];
    Span<SimpleElementCompositeDraw> draws;
    uint32 drawCount = 0;
    graphics::Viewport viewport;
    graphics::ScissorRect scissor;
};

// 그룹 깊이 pass다(39.5f절): 가리는 삼각형 구간들을 깊이만 그린다.
struct SimpleElementGroupDepthRecord {
    GraphBuffer vertices;
    graphics::PipelineHandle pipeline;
    Span<SimpleElementRange> ranges;
    IntVec2 size;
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

// 합성 PS 퍼뮤테이션과 그 묶음 slot을 찾는다. 없으면 NotFound다(옛 쿠킹 — 호출자가 Error 한 번).
Result<SimpleElementCompositeShader>
FindSimpleElementCompositeShader(ShaderSet& shaders, bool groupDepth, bool textured) noexcept {
    using ResultType = Result<SimpleElementCompositeShader>;
    const uint32 permutation = (textured ? SimpleElementCompositeTexturedPermutationBit : 0u) |
                               (groupDepth ? SimpleElementCompositeGroupDepthPermutationBit : 0u);
    auto pixel = shaders.FindEntry(SimpleElementCompositePixelType.hash, shader::NoVertexInputType,
                                   permutation);
    const shader::ShaderBindingLayout* layout =
        pixel ? shaders.BindingLayout(pixel.Value()) : nullptr;
    if (layout == nullptr) {
        return ResultType::Failure(ErrorCode::NotFound);
    }

    SimpleElementCompositeShader found;
    found.pixelEntry = pixel.Value();
    auto sceneDepth = graphics::FindTextureSlot(*layout, SimpleElementSceneDepthName);
    if (!sceneDepth) {
        return ResultType::Failure(ErrorCode::NotFound);
    }

    found.sceneDepthSlot = sceneDepth.Value();
    if (groupDepth) {
        auto slot = graphics::FindTextureSlot(*layout, SimpleElementGroupDepthName);
        if (!slot) {
            return ResultType::Failure(ErrorCode::NotFound);
        }

        found.groupDepthSlot = slot.Value();
    }

    if (textured) {
        auto sprite = FindSimpleSpriteSlots(shaders, pixel.Value());
        if (!sprite) {
            return ResultType::Failure(sprite.Error());
        }

        found.sprite = sprite.Value();
    }

    return ResultType::Success(found);
}

// 그룹 깊이 pass를 더한다(39.5f절): 출력 사각형 크기의 임시 깊이를 0으로 지우고 ranges(vertices
// 안의 구간)를 GreaterEqual·쓰기, 양면으로 그린다. 합성과 같은 정점·같은 크기의 viewport라 깊이가
// 같다. 결과는 그 깊이 텍스처다. 오류: 파이프라인·그래프 실패.
Result<GraphTexture> AddSimpleElementGroupDepthPass(RenderGraph& graph, PipelineCache& cache,
                                                    ShaderSet& shaders, uint32 vertexEntry,
                                                    GraphBuffer vertices,
                                                    Span<SimpleElementRange> ranges,
                                                    IntVec2 size) noexcept {
    using ResultType = Result<GraphTexture>;
    // 파이프라인에는 PS가 꼭 있어야 한다. 이 PS는 아무것도 쓰지 않는다.
    auto pixel = shaders.FindEntry(SimpleElementDepthPixelType.hash, shader::NoVertexInputType, 0);
    if (!pixel) {
        return ResultType::Failure(ErrorCode::NotFound);
    }

    graphics::VertexAttribute attributes[SimpleElementAttributeCount];
    graphics::VertexStream stream;
    FillSimpleElementLayout(attributes, stream);
    GraphicsPipelineRequest request;
    request.set = &shaders;
    request.vertexEntry = vertexEntry;
    request.pixelEntry = pixel.Value();
    request.state.layout.attributes =
        Span<const graphics::VertexAttribute>(attributes, SimpleElementAttributeCount);
    request.state.layout.streams = Span<const graphics::VertexStream>(&stream, 1);
    request.state.topology = graphics::PrimitiveTopology::TriangleList;
    request.state.colorTargetCount = 0;
    request.state.depthFormat = SimpleElementGroupDepthFormat;
    request.state.depthStencil = DepthReadWrite();
    auto pipeline = cache.FindOrCreate(request);
    if (!pipeline) {
        return ResultType::Failure(pipeline.Error());
    }

    graphics::TextureDesc desc;
    desc.width = static_cast<uint32>(size.x);
    desc.height = static_cast<uint32>(size.y);
    desc.format = SimpleElementGroupDepthFormat;
    desc.usage = graphics::TextureUsage::DepthStencil;
    auto texture = graph.CreateTexture(desc, "SimpleElementGroupDepth");
    auto record = graph.Arena().TryNew<SimpleElementGroupDepthRecord>();
    if (!texture || !record) {
        return ResultType::Failure(!texture ? texture.Error() : record.Error());
    }

    *record.Value() = SimpleElementGroupDepthRecord{vertices, pipeline.Value(), ranges, size};
    GraphDepthTarget depth;
    depth.texture = texture.Value();
    GraphPassAccesses accesses(graph);
    accesses.DepthTarget(depth).Buffer(vertices, graphics::ResourceAccess::VertexOrIndex);
    const SimpleElementGroupDepthRecord* captured = record.Value();
    auto added = graph.AddPass(
        GroupDepthPassName, GraphPassKind::Raster, GraphPassFlags::None, accesses,
        [captured](GraphPassContext& pass) noexcept {
            graphics::CommandContext& commands = pass.Commands();
            commands.SetViewport(
                graphics::Viewport{0.0f, 0.0f, static_cast<float>(captured->size.x),
                                   static_cast<float>(captured->size.y), 0.0f, 1.0f});
            commands.SetScissor(graphics::ScissorRect{0, 0, static_cast<uint32>(captured->size.x),
                                                      static_cast<uint32>(captured->size.y)});
            commands.SetPipeline(captured->pipeline);
            const graphics::VertexBufferBinding binding{pass.Buffer(captured->vertices), 0};
            commands.SetVertexBuffers(0, Span<const graphics::VertexBufferBinding>(&binding, 1));
            for (const SimpleElementRange& range : captured->ranges) {
                commands.Draw(range.vertexCount, 1, range.firstVertex);
            }
        });
    return added ? ResultType::Success(texture.Value()) : ResultType::Failure(added.Error());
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

Vec2 SimpleElementGroupMargin(const RenderView& view) noexcept {
    // 직교는 보이는 폭, 원근은 거리 1 cm마다의 보이는 폭이다.
    const double width = 2.0 / view.viewToClip.At(0, 0);
    if (view.projection == ViewProjection::Perspective) {
        // 거리 d의 장치 깊이는 near / d라, 거리의 r배 뒤는 깊이의 약 r배만큼 작다.
        return Vec2(static_cast<float>(width * SimpleElementOverlayWidthRatio), 0.0f);
    }

    return Vec2(0.0f, static_cast<float>(width * SimpleElementOverlayWidthRatio /
                                         (view.orthoFarPlane - view.nearPlane)));
}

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
        if (inputs.hitProxy) {
            request.state.colorTargetCount = 2;
            request.state.colorFormats[1] = graphics::PixelFormat::RGBA8Unorm;
        }

        request.state.depthFormat = inputs.depthFormat;
        request.state.depthStencil = DepthReadWrite();
        if (mode == SimpleDepthMode::Always) {
            request.state.depthStencil.depthCompare = graphics::CompareFunction::Always;
        }

        request.state.sampleCount = inputs.sampleCount;
        return cache.FindOrCreate(request);
    };

    // 정점을 묶음 차례로 한 버퍼에 잇는다.
    const bool spritesDrawable = HasSimpleElementTextureSource(inputs.textures);
    const usize runCount =
        spritesDrawable ? SimpleSpriteRunCount(*inputs.vertices, inputs.collectionMask) : 0;
    auto record = graph.Arena().TryNew<SimpleElementRecord>();
    if (!record) {
        return Result<void>::Failure(record.Error());
    }

    // sprite run은 덮는 묶음에서 두 번 그린다(그 묶음의 선·삼각형과 같다).
    auto drawStorage = graph.Arena().TryNewArray<SimpleElementDraw>(
        MaxSimpleElementUntexturedDraws + runCount * 2);
    if (!drawStorage) {
        return Result<void>::Failure(drawStorage.Error());
    }

    record.Value()->draws = drawStorage.Value();
    record.Value()->sprite = spriteSlots.Value();

    const uint32 total = inputs.vertices->VertexCount();
    // 두 번 그리는 묶음도 정점은 한 번만 싣고 그리기 둘이 같은 구간을 쓴다.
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
    Range lines[RenderSimpleElementCollectionCount][SimpleElementLayerCount];
    Range triangles[RenderSimpleElementCollectionCount][SimpleElementLayerCount];
    Range sprites[RenderSimpleElementCollectionCount][SimpleElementLayerCount];
    for (uint32 collection = 0; collection < RenderSimpleElementCollectionCount; ++collection) {
        for (uint32 group = 0; group < SimpleElementLayerCount; ++group) {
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
    // 덮는 묶음은 두 번 그린다: 앞의 물체를 덮어쓴 뒤, 그 묶음 안의 앞뒤를 맞춘다. 화면 그림은
    // Foreground가 덮고, hit proxy 그림은 UE 수집기 단순 요소처럼 Foreground는 깊이 시험만 하고
    // view가 직접 그린 요소만 덮는다(SceneHitProxyRendering.cpp:478–482·529–573, 49.8절 2).
    struct Step {
        uint32 layer = 0;
        SimpleDepthMode mode = SimpleDepthMode::Test;
    };
    const Step sceneSteps[] = {{world, SimpleDepthMode::Test},
                               {foreground, SimpleDepthMode::Always},
                               {foreground, SimpleDepthMode::Test}};
    const Step hitProxySteps[MaxSimpleElementSteps] = {
        {world, SimpleDepthMode::Test},
        {foreground, SimpleDepthMode::Test},
        {SimpleElementHitProxyTopLayer, SimpleDepthMode::Always},
        {SimpleElementHitProxyTopLayer, SimpleDepthMode::Test}};
    for (const Step& step :
         inputs.hitProxy ? Span<const Step>(hitProxySteps) : Span<const Step>(sceneSteps)) {
        for (uint32 collection = 0; collection < RenderSimpleElementCollectionCount; ++collection) {
            if ((inputs.collectionMask & (1u << collection)) == 0) {
                continue;
            }

            if (auto added = addDraw(lines[collection][step.layer],
                                     graphics::PrimitiveTopology::LineList, step.mode);
                !added) {
                return added;
            }

            if (auto added = addDraw(triangles[collection][step.layer],
                                     graphics::PrimitiveTopology::TriangleList, step.mode);
                !added) {
                return added;
            }

            if (auto added = addSprites(inputs.vertices->batches[collection][step.layer],
                                        sprites[collection][step.layer], step.mode);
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
    accesses.ColorTarget(color);
    if (inputs.hitProxy) {
        GraphColorTarget section = color;
        section.texture = inputs.hitProxySections;
        accesses.ColorTarget(section);
    }

    accesses.DepthTarget(depth).Buffer(buffer.Value(), graphics::ResourceAccess::VertexOrIndex);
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

Result<SimpleElementCompositePasses>
AddSimpleElementComposite(RenderGraph& graph, PipelineCache& cache, ShaderSet& shaders,
                          const SimpleElementCompositeInputs& inputs) noexcept {
    using ResultType = Result<SimpleElementCompositePasses>;
    if (inputs.vertices == nullptr) {
        return ResultType::Success({});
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
        return ResultType::Success({});
    }

    auto vertex = shaders.FindEntry(SimpleElementVertexType.hash, shader::NoVertexInputType, 0);
    if (!vertex) {
        return ResultType::Failure(ErrorCode::NotFound);
    }

    // 그룹을 가리는 삼각형이 있으면 Foreground는 그룹 깊이 퍼뮤테이션으로 그린다(39.5f절).
    const uint32 foreground = static_cast<uint32>(RenderDepthGroup::Foreground);
    const Array<SimpleElementRange>& occluders = batches[foreground].occluders;
    const bool groupDepth = !occluders.IsEmpty();
    SimpleElementCompositeShader found[2][2];
    for (uint32 grouped = 0; grouped < (groupDepth ? 2u : 1u); ++grouped) {
        for (uint32 textured = 0; textured < 2; ++textured) {
            auto shader = FindSimpleElementCompositeShader(shaders, grouped != 0, textured != 0);
            if (!shader) {
                return ResultType::Failure(shader.Error());
            }

            found[grouped][textured] = shader.Value();
        }
    }

    graphics::VertexAttribute attributes[SimpleElementAttributeCount];
    graphics::VertexStream stream;
    FillSimpleElementLayout(attributes, stream);
    auto record = graph.Arena().TryNew<SimpleElementCompositeRecord>();
    auto bytes = graph.Arena().TryNewArray<uint8>(total * SimpleElementVertexStride);
    auto drawStorage = graph.Arena().TryNewArray<SimpleElementCompositeDraw>(
        MaxSimpleElementCompositeUntexturedDraws + occluders.Size() * 2 + runCount);
    if (!record || !bytes || !drawStorage) {
        return ResultType::Failure(ErrorCode::OutOfMemory);
    }

    SimpleElementCompositeRecord& data = *record.Value();
    data.draws = drawStorage.Value();
    for (uint32 grouped = 0; grouped < 2; ++grouped) {
        for (uint32 textured = 0; textured < 2; ++textured) {
            data.shaders[grouped][textured] = found[grouped][textured];
        }
    }

    auto occluderRanges = graph.Arena().TryNewArray<SimpleElementRange>(occluders.Size());
    if (!occluderRanges) {
        return ResultType::Failure(occluderRanges.Error());
    }

    GraphPassAccesses accesses(graph);
    auto declaredStorage = graph.Arena().TryNewArray<GraphTexture>(runCount);
    if (!declaredStorage) {
        return ResultType::Failure(declaredStorage.Error());
    }

    SimpleSpriteDeclared declared{declaredStorage.Value(), 0};
    const auto pipelineFor = [&](graphics::PrimitiveTopology topology,
                                 const SimpleElementCompositeShader& shader) noexcept {
        GraphicsPipelineRequest request;
        request.set = &shaders;
        request.vertexEntry = vertex.Value();
        request.pixelEntry = shader.pixelEntry;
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
        constants.depthOffsets = {inputs.sceneDepthJitter.x, inputs.sceneDepthJitter.y,
                                  inputs.groupMargin.x, inputs.groupMargin.y};
        const SimpleElementBatch& batch = batches[group];
        const auto append = [&](const Array<SimpleElementVertex>& list) noexcept -> uint32 {
            const uint32 first = cursor;
            platform::MemoryCopy(bytes.Value().Data() +
                                     static_cast<usize>(cursor) * SimpleElementVertexStride,
                                 list.Data(), list.Size() * sizeof(SimpleElementVertex));
            cursor += static_cast<uint32>(list.Size());
            return first;
        };
        const uint32 lineFirst = append(batch.lines);
        const uint32 triangleFirst = append(batch.triangles);
        const uint32 spriteFirst = spritesDrawable ? append(batch.sprites) : 0;
        const bool grouped = groupDepth && !world;
        const SimpleElementCompositeShader& shader = data.shaders[grouped ? 1 : 0][0];
        // 텍스처 없는 구간 하나를 그리기로 더한다(빈 구간은 없음).
        const auto addDraw =
            [&](graphics::PrimitiveTopology topology, uint32 first, uint32 count,
                const SimpleElementCompositeConstants& values) noexcept -> Result<void> {
            if (count == 0) {
                return Result<void>::Success();
            }

            auto pipeline = pipelineFor(topology, shader);
            if (!pipeline) {
                return Result<void>::Failure(pipeline.Error());
            }

            SimpleElementCompositeDraw& draw = data.draws[data.drawCount++];
            draw.pipeline = pipeline.Value();
            draw.shader = &shader;
            draw.groupDepth = grouped;
            draw.firstVertex = first;
            draw.vertexCount = count;
            draw.constants = values;
            return Result<void>::Success();
        };
        // 가리는 삼각형은 자기 깊이와 견주므로 반올림 몫만 둔다. 더 크면 얇은 메시의 뒷면이 비친다.
        SimpleElementCompositeConstants occluderConstants = constants;
        occluderConstants.depthOffsets.z = SimpleElementOccluderMargin;
        occluderConstants.depthOffsets.w = 0.0f;
        // 가리는 삼각형이 먼저다: 그 위에 얹은 선·점은 깊이가 같아(여유 안) 나중에 그려야 남는다.
        for (usize index = 0; grouped && index < occluders.Size(); ++index) {
            const SimpleElementRange range{triangleFirst + occluders[index].firstVertex,
                                           occluders[index].vertexCount};
            occluderRanges.Value()[index] = range;
            if (auto added = addDraw(graphics::PrimitiveTopology::TriangleList, range.firstVertex,
                                     range.vertexCount, occluderConstants);
                !added) {
                return ResultType::Failure(added.Error());
            }
        }

        if (auto added = addDraw(graphics::PrimitiveTopology::LineList, lineFirst,
                                 static_cast<uint32>(batch.lines.Size()), constants);
            !added) {
            return ResultType::Failure(added.Error());
        }

        // 나머지 삼각형(가리는 구간 사이)이다.
        uint32 drawn = 0;
        for (const SimpleElementRange& range : batch.occluders) {
            if (auto added = addDraw(graphics::PrimitiveTopology::TriangleList,
                                     triangleFirst + drawn, range.firstVertex - drawn, constants);
                !added) {
                return ResultType::Failure(added.Error());
            }

            drawn = range.firstVertex + range.vertexCount;
        }

        if (auto added = addDraw(graphics::PrimitiveTopology::TriangleList, triangleFirst + drawn,
                                 static_cast<uint32>(batch.triangles.Size()) - drawn, constants);
            !added) {
            return ResultType::Failure(added.Error());
        }

        if (!spritesDrawable || batch.spriteRuns.IsEmpty()) {
            continue;
        }

        const SimpleElementCompositeShader& spriteShader = data.shaders[grouped ? 1 : 0][1];
        auto spritePipeline = pipelineFor(graphics::PrimitiveTopology::TriangleList, spriteShader);
        if (!spritePipeline) {
            return ResultType::Failure(spritePipeline.Error());
        }

        // sprite run마다 그리기 하나다(텍스처가 Ready가 아니면 그리지 않는다 — 39.5c절 RS13c).
        for (const SimpleSpriteRun& run : batch.spriteRuns) {
            GraphTexture texture{};
            auto resolved =
                ResolveSimpleSpriteTexture(graph, inputs.textures, run.texture,
                                           inputs.outputTexture, accesses, declared, texture);
            if (!resolved) {
                return ResultType::Failure(resolved.Error());
            }

            if (!resolved.Value()) {
                continue;
            }

            SimpleElementCompositeDraw& draw = data.draws[data.drawCount++];
            draw.pipeline = spritePipeline.Value();
            draw.shader = &spriteShader;
            draw.groupDepth = grouped;
            draw.firstVertex = spriteFirst + run.firstVertex;
            draw.vertexCount = run.vertexCount;
            draw.constants = constants;
            draw.textured = true;
            draw.texture = texture;
        }
    }

    if (data.drawCount == 0) {
        // sprite 텍스처가 모두 아직 Ready가 아니다 — 이번 프레임 pass가 없다.
        return ResultType::Success({});
    }

    graphics::BufferDesc desc;
    desc.size = static_cast<uint64>(total) * SimpleElementVertexStride;
    desc.usage = graphics::BufferUsage::Vertex;
    auto buffer = graph.CreateBuffer(desc, "SimpleElementCompositeVertices");
    if (!buffer) {
        return ResultType::Failure(buffer.Error());
    }

    if (auto uploaded = graph.UploadBuffer(
            buffer.Value(), Span<const uint8>(bytes.Value().Data(), bytes.Value().Size()));
        !uploaded) {
        return ResultType::Failure(uploaded.Error());
    }

    data.vertices = buffer.Value();
    data.sceneDepth = inputs.sceneDepth;
    if (groupDepth) {
        auto depth =
            AddSimpleElementGroupDepthPass(graph, cache, shaders, vertex.Value(), buffer.Value(),
                                           occluderRanges.Value(), inputs.outputSize);
        if (!depth) {
            return ResultType::Failure(depth.Error());
        }

        data.groupDepth = depth.Value();
        accesses.Texture(data.groupDepth, graphics::ResourceAccess::SrvGraphics);
    }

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
                commands.SetTexture(graphics::ShaderStage::Pixel, draw.shader->sceneDepthSlot,
                                    pass.Texture(captured->sceneDepth));
                if (draw.groupDepth) {
                    commands.SetTexture(graphics::ShaderStage::Pixel, draw.shader->groupDepthSlot,
                                        pass.Texture(captured->groupDepth));
                }

                if (draw.textured && !BindSimpleSprite(pass, draw.shader->sprite, draw.texture)) {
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
        return ResultType::Failure(added.Error());
    }

    SimpleElementCompositePasses passes;
    passes.composites = 1;
    passes.groupDepths = groupDepth ? 1 : 0;
    return ResultType::Success(passes);
}

} // namespace rocks::render
