#include "../../RenderBase/Tests/RegistryShaderSet.h"
#include "../../RenderGraph/Tests/GraphTestSupport.h"

#include <Base/InitializerList.h>
#include <RenderBase/EngineShaderTypes.h>
#include <RenderBase/PipelineCache.h>
#include <RenderGraph/GraphPassAccesses.h>
#include <RenderGraph/RenderGraph.h>
#include <Renderer/SceneGpuFrame.h>
#include <Renderer/VirtualTextureGpu.h>
#include <RendererShaders/RendererShaderTypes.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>

#include "../../RenderBase/Tests/CapturedLogs.h"

// 가상 텍스처의 GPU 쪽 시험이다(Docs/Design/VirtualTexture 4장, 10.2절). 기록 장치로 pass와 자원,
// readback의 흐름을 본다. 그린 값은 Sandbox self-test가 본다.
using namespace rocks;
using namespace rocks::render;

namespace virtual_texture_gpu_tests_file {

using Op = testing::RecordingDevice::Op;

constexpr RenderSceneId GpuScene{1, 1, 0};
constexpr RenderSceneId GpuOtherScene{1, 1, 1};
constexpr uint32 PoolSide = 21;

TraceScopeName PatternName("VirtualTextureGpuTests.Pattern");

VirtualTexturePoolLayout SmallLayout(uint32 layers = 1) noexcept {
    VirtualTexturePoolLayout layout;
    layout.tileSize = 16;
    layout.border = 4;
    layout.layerCount = layers;
    for (uint32 layer = 0; layer < layers; ++layer) {
        layout.layers[layer] = graphics::PixelFormat::RGBA8Unorm;
    }

    return layout;
}

// 받은 페이지를 적고, 풀에 쓰는 pass를 하나 더한다.
struct RecordingProducer final : public VirtualTextureProducer {
    explicit RecordingProducer(Allocator& allocator) noexcept
        : pages(allocator), lastLayers(allocator) {
    }

    // layers에 쓰는 pass 하나를 더한다.
    static Result<void> Write(RenderGraph& graph, Span<const GraphTexture> layers) noexcept {
        GraphPassAccesses accesses(graph);
        for (const GraphTexture& layer : layers) {
            accesses.Texture(layer, graphics::ResourceAccess::CopyDestination);
        }

        auto pass = graph.AddPass(PatternName, GraphPassKind::Copy, GraphPassFlags::None, accesses,
                                  [](GraphPassContext&) noexcept {});
        return pass ? Result<void>::Success() : Result<void>::Failure(pass.Error());
    }

    bool Prepare(const VirtualTexturePage&) noexcept override {
        return ready;
    }

    Result<void> Produce(const VirtualTextureProduceContext& context,
                         Span<const VirtualTexturePageTarget> targets) noexcept override {
        ++calls;
        layerCount = context.layers.Size();
        for (const VirtualTexturePageTarget& target : targets) {
            if (auto added = pages.TryPushBack(target.page); !added) {
                return added;
            }

            lastOrigin = context.TileOrigin(target.tile);
            lastTile = target.tile;
            lastPool = target.pool;
        }

        lastLayers.Clear();
        if (auto kept = lastLayers.TryAppend(context.layers); !kept) {
            return kept;
        }

        if (error != ErrorCode::None) {
            return Result<void>::Failure(error);
        }

        return isDeferred ? Result<void>::Success() : Write(context.graph, context.layers);
    }

    bool ready = true;
    // pass를 더하지 않고 나중에 더할 것처럼 성공한다.
    bool isDeferred = false;
    ErrorCode error = ErrorCode::None;
    uint32 calls = 0;
    usize layerCount = 0;
    IntVec2 lastOrigin{-1, -1};
    uint32 lastTile = 0;
    VirtualTexturePoolId lastPool;
    Array<VirtualTexturePage> pages;
    Array<GraphTexture> lastLayers;
};

struct Bench {
    Bench() noexcept {
        graphs.device.MutableCaps().limits.textureSize2D = 16384;
        graphs.device.MutableCaps().limits.texelBufferElements = 1u << 27;
        VirtualTextureSettings settings;
        settings.poolSizeMegabytes = 1;
        settings.budget.pages = 4;
        textures.SetSettings(settings);
        opened = registered && shaders.ready && textures.Open(shaders.set).IsOk();
    }

    ~Bench() {
        textures.Release(graphs.device, retired);
        CHECK(graphs.device.LiveReadbacks() == 0);
    }

    static bool Register(shader::ShaderTypeRegistry& registry) noexcept {
        return registry.Register(EngineShaderTypes()) && registry.Register(RendererShaderTypes()) &&
               registry.RegisterVertexInputTypes(RendererVertexInputTypes()) && registry.Freeze();
    }

    VirtualTextureId Add(VirtualTextureProducer& producer, uint32 columns = 4, uint32 maxLevel = 2,
                         const RenderSceneId& scene = GpuScene,
                         const VirtualTexturePoolLayout& layout = SmallLayout()) noexcept {
        VirtualTextureDesc desc;
        desc.scene = scene;
        desc.columns = columns;
        desc.rows = columns;
        desc.maxLevel = maxLevel;
        desc.producer = &producer;
        auto added = textures.Add(graphs.device, layout, desc, graphs.frame);
        CHECK(added.IsOk());
        return added ? added.Value() : VirtualTextureId{};
    }

    SceneGpuFrame FrameOf(RenderGraph& graph) noexcept {
        return SceneGpuFrame{graphs.device, graphs.handles, graph,       cache,
                             shaders.set,   retired,        graphs.frame};
    }

    // 프레임 하나를 돈다. shown의 묶음과 view 0의 피드백을 남긴다. 그래프까지 성공했는지를
    // 돌려준다.
    bool Frame(VirtualTextureId shown, Span<const IntVec2> views, bool runGraph = true) noexcept {
        drawsBefore = graphs.Count(Op::Draw);
        RenderGraph graph(graphs.Next());
        const SceneGpuFrame frame{graphs.device, graphs.handles, graph,       cache,
                                  shaders.set,   retired,        graphs.frame};
        textures.BeginFrame(frame);
        textures.Update(GpuScene, frame.number);
        const Result<void> added = textures.AddPasses(frame, GpuScene);
        addError = added ? ErrorCode::None : added.Error();
        bool succeeded = added.IsOk();
        if (succeeded) {
            succeeded = textures.PrepareFeedback(frame, GpuScene, views).IsOk();
            CHECK(succeeded);
            const auto bound = textures.Binding(frame, shown);
            CHECK(bound.IsOk());
            binding = bound ? bound.Value() : VirtualTextureBinding{};
            feedback = textures.Feedback(GpuScene, 0);
        }

        succeeded = succeeded && runGraph && graph.Execute().IsOk();
        textures.Complete(succeeded);
        return succeeded;
    }

    bool Frame(VirtualTextureId shown) noexcept {
        const IntVec2 views[] = {IntVec2(64, 32)};
        return Frame(shown, views);
    }

    usize Draws() const noexcept {
        return graphs.Count(Op::Draw) - drawsBefore;
    }

    testing::GraphBench graphs;
    shader::ShaderTypeRegistry registry{graphs.allocator};
    bool registered = Register(registry);
    testing::RegistryShaderSet shaders{graphs.allocator, graphs.device, registry};
    PipelineCache cache{graphs.allocator, graphs.device};
    Array<RenderHandle> retired{graphs.allocator};
    test::NFailAllocator textureMemory{graphs.allocator};
    VirtualTextureGpu textures{textureMemory};
    bool opened = false;
    // 마지막 프레임의 것이다.
    ErrorCode addError = ErrorCode::None;
    VirtualTextureBinding binding;
    VirtualTextureFeedbackBinding feedback;
    usize drawsBefore = 0;
};

TEST(VirtualTextureGpu_PoolTilesFitTheBudgetAndTheDevice) {
    graphics::DeviceLimits limits;
    limits.textureSize2D = 16384;
    limits.texelBufferElements = 1u << 27;
    VirtualTexturePoolLayout layout;
    layout.layerCount = 2;
    layout.layers[0] = graphics::PixelFormat::BC7Unorm;
    layout.layers[1] = graphics::PixelFormat::BC7Unorm;
    // 136² byte씩 두 layer가 64 MB에 1814개 든다.
    const IntVec2 tiles = VirtualTextureGpu::PoolTiles(limits, layout, 64);
    CHECK(tiles.x == 42);
    CHECK(tiles.y == 43);
    limits.textureSize2D = 1024;
    const IntVec2 narrow = VirtualTextureGpu::PoolTiles(limits, layout, 64);
    CHECK(narrow.x == 7);
    CHECK(narrow.y == 7);
    // 페이지 테이블 고치기 목록이 typed 버퍼 하나에 들어가는 만큼이다.
    limits.textureSize2D = 16384;
    limits.texelBufferElements = 800;
    const IntVec2 fewEdits = VirtualTextureGpu::PoolTiles(limits, layout, 64);
    CHECK(fewEdits.x * fewEdits.y == 100);

    limits.texelBufferElements = 1u << 27;
    layout.border = 3;
    CHECK(VirtualTextureGpu::PoolTiles(limits, layout, 64).x == 0);
    layout.border = 4;
    layout.layerCount = 0;
    CHECK(VirtualTextureGpu::PoolTiles(limits, layout, 64).x == 0);
    layout.layerCount = VirtualTextureMaxLayers + 1;
    CHECK(VirtualTextureGpu::PoolTiles(limits, layout, 64).x == 0);
    layout.layerCount = 1;
    layout.tileSize = 4096;
    CHECK(VirtualTextureGpu::PoolTiles(limits, layout, 1).x == 0);
}

TEST(VirtualTextureGpu_SettingsAreClamped) {
    Bench bench;
    VirtualTextureSettings settings;
    settings.feedbackTileSize = 20;
    settings.poolSizeMegabytes = 0;
    settings.maxAnisotropy = 0;
    bench.textures.SetSettings(settings);
    CHECK(bench.textures.Settings().feedbackTileSize == 32);
    CHECK(bench.textures.Settings().poolSizeMegabytes == 1);
    CHECK(bench.textures.Settings().maxAnisotropy == 1);
    settings.feedbackTileSize = 1;
    settings.maxAnisotropy = 100;
    bench.textures.SetSettings(settings);
    CHECK(bench.textures.Settings().feedbackTileSize == 4);
    CHECK(bench.textures.Settings().maxAnisotropy == 16);
    settings.feedbackTileSize = 1000;
    bench.textures.SetSettings(settings);
    CHECK(bench.textures.Settings().feedbackTileSize == VirtualTextureMaxFeedbackTileSize);
}

TEST(VirtualTextureGpu_AddChecksTheShapeAndSharesPools) {
    Bench bench;
    RecordingProducer producer(bench.graphs.allocator);
    VirtualTextureDesc desc;
    desc.scene = GpuScene;
    desc.columns = 32;
    desc.rows = 32;
    desc.maxLevel = 5;
    const auto errorOf = [&](const VirtualTexturePoolLayout& layout) noexcept {
        auto added = bench.textures.Add(bench.graphs.device, layout, desc, 0);
        return added ? ErrorCode::None : added.Error();
    };
    CHECK(errorOf(SmallLayout()) == ErrorCode::InvalidArgument);
    desc.producer = &producer;
    CHECK(errorOf(SmallLayout(0)) == ErrorCode::InvalidArgument);
    CHECK(bench.textures.PoolCount() == 0);
    CHECK(errorOf(SmallLayout()) == ErrorCode::None);
    CHECK(errorOf(SmallLayout()) == ErrorCode::None);
    REQUIRE(bench.textures.PoolCount() == 1);
    CHECK(bench.textures.PoolStatistics(0).tiles.x == static_cast<int32>(PoolSide));
    CHECK(bench.textures.PoolStatistics(0).tiles.y == static_cast<int32>(PoolSide));
    CHECK(errorOf(SmallLayout(2)) == ErrorCode::None);
    CHECK(bench.textures.PoolCount() == 2);
    // 잠글 페이지 1024개는 타일 441개에 들어가지 않는다.
    desc.maxLevel = 0;
    CHECK(errorOf(SmallLayout()) == ErrorCode::InvalidArgument);
}

TEST(VirtualTextureGpu_NothingHappensWithoutVirtualTextures) {
    Bench bench;
    REQUIRE(bench.opened);
    CHECK(bench.Frame(VirtualTextureId{}));
    CHECK(!bench.binding.ready);
    CHECK(bench.feedback.board.IsNull());
    CHECK(bench.graphs.Count(Op::CreateTexture) == 0);
    CHECK(bench.Draws() == 0);
}

TEST(VirtualTextureGpu_DrawsLockedPagesThenBinds) {
    Bench bench;
    REQUIRE(bench.opened);
    RecordingProducer producer(bench.graphs.allocator);
    const VirtualTextureId id = bench.Add(producer);
    REQUIRE(bench.Frame(id));
    CHECK(producer.pages.Size() == 1);
    CHECK(producer.layerCount == 1);
    CHECK(producer.lastOrigin.x == static_cast<int32>(producer.lastTile % PoolSide * 24));
    CHECK(producer.lastOrigin.y == static_cast<int32>(producer.lastTile / PoolSide * 24));
    // 가장 거친 페이지는 세 mip에 모두 그린다.
    CHECK(bench.Draws() == 3);
    // 이 그래프가 성공한 다음 프레임부터 보인다.
    CHECK(!bench.binding.ready);
    CHECK(bench.feedback.board.IsNull());

    REQUIRE(bench.Frame(id));
    CHECK(producer.calls == 1);
    CHECK(bench.Draws() == 0);
    CHECK(bench.binding.ready);
    CHECK(!bench.binding.pageTable.IsNull());
    CHECK(!bench.binding.layers[0].IsNull());
    CHECK(bench.binding.layers[1].IsNull());
    CHECK(bench.binding.constants.tile.w == 1.0f);
    CHECK(!bench.feedback.board.IsNull());
    CHECK(bench.feedback.constants.virtualTextureFeedbackSelection.x == 16);
}

// 전체가 16384²페이지여도 테이블 텍스처는 1024²이고, 거친 페이지는 거친 쪽의 mip에만 그린다.
TEST(VirtualTextureGpu_AdaptiveTableIsSmall) {
    Bench bench;
    REQUIRE(bench.opened);
    RecordingProducer producer(bench.graphs.allocator);
    VirtualTextureDesc desc;
    desc.scene = GpuScene;
    desc.columns = 1u << 14;
    desc.rows = 1u << 14;
    desc.maxLevel = 14;
    desc.isAdaptive = true;
    desc.producer = &producer;
    auto added = bench.textures.Add(bench.graphs.device, SmallLayout(), desc, bench.graphs.frame);
    REQUIRE(added);
    const VirtualTextureId id = added.Value();
    REQUIRE(bench.Frame(id));
    CHECK(producer.pages.Size() == 1);
    // level 8–14의 일곱 mip과 간접 값 하나다.
    CHECK(bench.Draws() >= 7 && bench.Draws() <= 8);
    REQUIRE(bench.Frame(id));
    CHECK(bench.Draws() == 0);
    REQUIRE(bench.binding.ready);
    CHECK(bench.binding.constants.pages.x == 16384.0f);
    CHECK(bench.binding.constants.pool.w == 8.0f);

    // 칸 안의 페이지를 미리 부르면 칸이 자리를 갖고 간접 값도 그린다.
    VirtualTextureRegion region;
    region.max = Vec2d{1.0 / 4096.0, 1.0 / 4096.0};
    REQUIRE(bench.textures.Preload(id, region, 2).IsOk());
    REQUIRE(bench.Frame(id));
    CHECK(producer.pages.Size() == 2);
    CHECK(bench.Draws() >= 2);
    REQUIRE(bench.Frame(id));
    CHECK(bench.binding.ready);
    CHECK(bench.graphs.device.ValidationErrorCount() == 0);
}

TEST(VirtualTextureGpu_DrawsOnlyTheMipsThatChanged) {
    Bench bench;
    REQUIRE(bench.opened);
    RecordingProducer producer(bench.graphs.allocator);
    const VirtualTextureId id = bench.Add(producer);
    REQUIRE(bench.Frame(id));
    VirtualTextureRegion region;
    region.max = Vec2d(0.5, 0.5);
    REQUIRE(bench.textures.Preload(id, region, 1).IsOk());
    REQUIRE(bench.Frame(id));
    CHECK(producer.pages.Size() == 2);
    // level 1의 페이지는 mip 0과 1에 나타난다.
    CHECK(bench.Draws() == 2);
    REQUIRE(bench.Frame(id));
    CHECK(bench.Draws() == 0);
}

TEST(VirtualTextureGpu_StartsOverWhenTheFirstGraphFails) {
    Bench bench;
    REQUIRE(bench.opened);
    RecordingProducer producer(bench.graphs.allocator);
    const VirtualTextureId id = bench.Add(producer);
    bench.graphs.device.SetCreateTextureError(ErrorCode::OutOfMemory);
    CHECK(!bench.Frame(id));
    bench.graphs.device.SetCreateTextureError(ErrorCode::None);
    CHECK(!bench.textures.System().IsReady(id));
    REQUIRE(bench.Frame(id));
    CHECK(producer.pages.Size() == 2);
    CHECK(bench.Draws() == 3);
    REQUIRE(bench.Frame(id));
    CHECK(bench.binding.ready);
}

TEST(VirtualTextureGpu_RedoesPagesOfAGraphThatDidNotRun) {
    Bench bench;
    REQUIRE(bench.opened);
    RecordingProducer producer(bench.graphs.allocator);
    const VirtualTextureId id = bench.Add(producer);
    REQUIRE(bench.Frame(id));
    REQUIRE(bench.Frame(id));
    VirtualTextureRegion region;
    region.max = Vec2d(0.25, 0.25);
    REQUIRE(bench.textures.Preload(id, region, 0).IsOk());
    const IntVec2 views[] = {IntVec2(64, 32)};
    CHECK(!bench.Frame(id, views, false));
    CHECK(producer.pages.Size() == 2);
    REQUIRE(bench.Frame(id));
    // 페이지를 다시 만들고 테이블 전체를 다시 그린다. 잠근 페이지는 남아 있다.
    CHECK(producer.pages.Size() == 3);
    CHECK(bench.Draws() == 3);
    CHECK(bench.binding.ready);
}

// 그래프는 pass 안의 실패를 모른다. 테이블을 고치지 못한 프레임은 그래프의 실패와 같이 다룬다.
TEST(VirtualTextureGpu_WritesTheTableAgainAfterAPassFails) {
    Bench bench;
    REQUIRE(bench.opened);
    RecordingProducer producer(bench.graphs.allocator);
    const VirtualTextureId id = bench.Add(producer);
    bench.graphs.device.SetDrawConstantFailure(0);
    (void)bench.Frame(id);
    CHECK(!bench.textures.System().IsReady(id));
    REQUIRE(bench.Frame(id));
    CHECK(bench.Draws() == 3);
    REQUIRE(bench.Frame(id));
    REQUIRE(bench.binding.ready);

    VirtualTextureRegion region;
    region.max = Vec2d(0.25, 0.25);
    REQUIRE(bench.textures.Preload(id, region, 0).IsOk());
    bench.graphs.device.SetDrawConstantFailure(0);
    (void)bench.Frame(id);
    CHECK(producer.pages.Size() == 3);
    REQUIRE(bench.Frame(id));
    CHECK(producer.pages.Size() == 4);
    CHECK(bench.Draws() == 3);
    CHECK(bench.binding.ready);
}

// 새 페이지를 고를 메모리가 없어도 밀린 고치기는 한다.
TEST(VirtualTextureGpu_UpdatesTheTableWithoutMemoryForPages) {
    Bench bench;
    REQUIRE(bench.opened);
    RecordingProducer producer(bench.graphs.allocator);
    const VirtualTextureId id = bench.Add(producer);
    // 피드백을 읽는 자리의 할당이 끼지 않도록 view를 주지 않는다.
    const Span<const IntVec2> none;
    REQUIRE(bench.Frame(id, none));
    REQUIRE(bench.Frame(id, none));
    // 테이블 전체를 다시 써야 하는 상태로 만든다.
    CHECK(!bench.Frame(id, none, false));
    VirtualTextureSettings settings = bench.textures.Settings();
    settings.budget.lockedPages = 4096;
    bench.textures.SetSettings(settings);
    VirtualTextureRegion region;
    region.max = Vec2d(0.25, 0.25);
    REQUIRE(bench.textures.Preload(id, region, 0).IsOk());
    bench.textureMemory.FailOnAttempt(1);
    REQUIRE(bench.Frame(id, none));
    bench.textureMemory.DisableFailure();
    CHECK(producer.pages.Size() == 1);
    CHECK(bench.Draws() == 3);
    CHECK(bench.binding.ready);
    REQUIRE(bench.Frame(id, none));
    CHECK(producer.pages.Size() == 2);
}

// 이 프레임에 고치지 않은 테이블은 다른 페이지가 쓰는 타일을 가리킬 수 있으므로 묶지 않는다.
TEST(VirtualTextureGpu_DoesNotBindATableThatWaitsForEdits) {
    Bench bench;
    REQUIRE(bench.opened);
    RecordingProducer producer(bench.graphs.allocator);
    const VirtualTextureId id = bench.Add(producer);
    REQUIRE(bench.Frame(id));
    REQUIRE(bench.Frame(id));
    const IntVec2 views[] = {IntVec2(64, 32)};
    CHECK(!bench.Frame(id, views, false));
    {
        RenderGraph graph(bench.graphs.Next());
        const SceneGpuFrame frame{bench.graphs.device, bench.graphs.handles, graph,
                                  bench.cache,         bench.shaders.set,    bench.retired,
                                  bench.graphs.frame};
        bench.textures.BeginFrame(frame);
        const auto bound = bench.textures.Binding(frame, id);
        REQUIRE(bound.IsOk());
        CHECK(!bound.Value().ready);
        bench.textures.Complete(false);
    }

    REQUIRE(bench.Frame(id));
    CHECK(bench.binding.ready);
}

TEST(VirtualTextureGpu_ProducerErrorsFailTheFrame) {
    Bench bench;
    REQUIRE(bench.opened);
    RecordingProducer producer(bench.graphs.allocator);
    producer.error = ErrorCode::IoError;
    const VirtualTextureId id = bench.Add(producer);
    CHECK(!bench.Frame(id));
    CHECK(bench.addError == ErrorCode::IoError);
    producer.error = ErrorCode::None;
    REQUIRE(bench.Frame(id));
    CHECK(bench.Draws() == 3);
    REQUIRE(bench.Frame(id));
    CHECK(bench.binding.ready);
}

// 아무도 쓰지 않은 텍스처를 내보내면 그래프 전체가 실패한다. 생산자가 새 풀에 쓰기 전에 실패하거나
// 나중에 쓰기로 하고 쓰지 않아도 장면의 다른 pass는 돌아야 한다.
TEST(VirtualTextureGpu_AFailureBeforeTheFirstWriteLeavesTheGraphIntact) {
    for (const bool isDeferred : {false, true}) {
        Bench bench;
        REQUIRE(bench.opened);
        RecordingProducer producer(bench.graphs.allocator);
        producer.error = isDeferred ? ErrorCode::None : ErrorCode::IoError;
        producer.isDeferred = isDeferred;
        const VirtualTextureId id = bench.Add(producer, 4, 2, GpuScene, SmallLayout(2));
        for (uint32 step = 0; step < 2; ++step) {
            RenderGraph graph(bench.graphs.Next());
            const SceneGpuFrame frame = bench.FrameOf(graph);
            bench.textures.BeginFrame(frame);
            bench.textures.Update(GpuScene, frame.number);
            CHECK(bench.textures.AddPasses(frame, GpuScene).IsOk() == isDeferred);
            bench.textures.Fail(GpuScene);
            const auto bound = bench.textures.Binding(frame, id);
            CHECK((bound.IsOk() && !bound.Value().ready));
            const bool executed = graph.Execute().IsOk();
            CHECK(executed);
            bench.textures.Complete(executed);
        }

        producer.error = ErrorCode::None;
        producer.isDeferred = false;
        REQUIRE((bench.Frame(id) && bench.Frame(id)));
        CHECK(bench.binding.ready);
    }
}

// 나중에 쓰는 쪽은 쓴 layer만 다음 프레임에 이어진다.
TEST(VirtualTextureGpu_KeepsOnlyTheLayersThatWereWritten) {
    Bench bench;
    REQUIRE(bench.opened);
    RecordingProducer producer(bench.graphs.allocator);
    producer.isDeferred = true;
    const VirtualTextureId id = bench.Add(producer, 4, 2, GpuScene, SmallLayout(2));
    {
        RenderGraph graph(bench.graphs.Next());
        const SceneGpuFrame frame = bench.FrameOf(graph);
        bench.textures.BeginFrame(frame);
        bench.textures.Update(GpuScene, frame.number);
        REQUIRE(bench.textures.AddPasses(frame, GpuScene));
        REQUIRE(producer.lastLayers.Size() == 2);
        REQUIRE(RecordingProducer::Write(graph, producer.lastLayers.View().Left(1)));
        REQUIRE(bench.textures.KeepLayers(frame, producer.lastPool));
        // 두 번 불러도 한 번만 내보낸다.
        REQUIRE(bench.textures.KeepLayers(frame, producer.lastPool));
        bench.textures.Fail(GpuScene);
        const bool executed = graph.Execute().IsOk();
        CHECK(executed);
        bench.textures.Complete(executed);
    }

    producer.isDeferred = false;
    REQUIRE((bench.Frame(id) && bench.Frame(id)));
    CHECK(bench.binding.ready);
}

// 잃은 풀을 비울 메모리도 없으면 그 풀만 쓰지 못하고 그래프는 돈다.
TEST(VirtualTextureGpu_ALostPoolThatCannotBeEmptiedLeavesTheGraphIntact) {
    Bench bench;
    REQUIRE(bench.opened);
    RecordingProducer producer(bench.graphs.allocator);
    const VirtualTextureId id = bench.Add(producer);
    bench.graphs.device.SetCreateTextureError(ErrorCode::OutOfMemory);
    CHECK(!bench.Frame(id));
    bench.graphs.device.SetCreateTextureError(ErrorCode::None);
    {
        RenderGraph graph(bench.graphs.Next());
        const SceneGpuFrame frame = bench.FrameOf(graph);
        bench.textureMemory.FailFromAttempt(1);
        bench.textures.BeginFrame(frame);
        bench.textureMemory.DisableFailure();
        bench.textures.Update(GpuScene, frame.number);
        CHECK(bench.textures.AddPasses(frame, GpuScene).Error() == ErrorCode::NotReady);
        bench.textures.Fail(GpuScene);
        const bool executed = graph.Execute().IsOk();
        CHECK(executed);
        bench.textures.Complete(executed);
    }

    REQUIRE((bench.Frame(id) && bench.Frame(id)));
    CHECK(bench.binding.ready);
}

TEST(VirtualTextureGpu_WaitsForTheProducer) {
    Bench bench;
    REQUIRE(bench.opened);
    RecordingProducer producer(bench.graphs.allocator);
    producer.ready = false;
    const VirtualTextureId id = bench.Add(producer);
    REQUIRE(bench.Frame(id));
    REQUIRE(bench.Frame(id));
    CHECK(producer.calls == 0);
    CHECK(!bench.binding.ready);
    producer.ready = true;
    REQUIRE(bench.Frame(id));
    REQUIRE(bench.Frame(id));
    CHECK(producer.calls == 1);
    CHECK(bench.binding.ready);
}

TEST(VirtualTextureGpu_FeedbackBringsPages) {
    Bench bench;
    REQUIRE(bench.opened);
    RecordingProducer first(bench.graphs.allocator);
    RecordingProducer second(bench.graphs.allocator);
    const VirtualTextureId other = bench.Add(first);
    const VirtualTextureId wanted = bench.Add(second, 2048, 11);
    // 모든 칸이 공간 1의 한 페이지를 원하는 판이다.
    constexpr uint8 Fill = 0x11;
    constexpr uint32 Cell = 0x1111'1111;
    const VirtualTextureRequest request = DecodeVirtualTextureRequest(Cell);
    REQUIRE(request.space == bench.textures.System().Space(wanted));
    bench.graphs.device.SetReadbackFill(Fill);
    REQUIRE(bench.Frame(wanted));
    // 판을 그리는 프레임, 요청하는 프레임, 읽어서 만드는 프레임이다.
    REQUIRE(bench.Frame(wanted));
    CHECK(bench.graphs.device.LiveReadbacks() == 0);
    REQUIRE(bench.Frame(wanted));
    CHECK(bench.graphs.device.LiveReadbacks() == 1);
    CHECK(second.pages.Size() == 1);
    REQUIRE(bench.Frame(wanted));
    CHECK(second.pages.Contains(request.page));
    CHECK(bench.textures.System().Pages(wanted)->Find(request.page) !=
          VirtualTexturePageMap::NoTile);
    CHECK(first.pages.Size() == 1);
    CHECK(bench.textures.System().Contains(other));
}

TEST(VirtualTextureGpu_WarnsOnceAboutASmallPool) {
    render::testing::CapturedLogs logs;
    LogInstallScope installed(logs.logs);
    Bench bench;
    REQUIRE(bench.opened);
    RecordingProducer producer(bench.graphs.allocator);
    (void)bench.Add(producer);
    // 1 MB에 타일 셋이 들고, 하나는 비워 두고 하나는 잠근다. 남은 하나를 요청과 그 앞선 요청이
    // 다툰다.
    VirtualTexturePoolLayout large = SmallLayout();
    large.tileSize = 256;
    const VirtualTextureId id = bench.Add(producer, 2048, 11, GpuScene, large);
    bench.graphs.device.SetReadbackFill(0x11);
    for (uint32 frame = 0; frame < 8; ++frame) {
        REQUIRE(bench.Frame(id));
    }

    CHECK(bench.textures.System().Statistics().rejected > 0);
    CHECK(logs.Count(LogLevel::Warning,
                     "Virtual texture pool of {Megabytes} MB is too small: {Pages} pages on "
                     "screen found no room and show a coarser level. Raise the pool size") == 1);
}

TEST(VirtualTextureGpu_FeedbackSurvivesReadbackTrouble) {
    Bench bench;
    REQUIRE(bench.opened);
    RecordingProducer producer(bench.graphs.allocator);
    const VirtualTextureId id = bench.Add(producer);
    bench.graphs.device.SetReadbackFill(0xFF);
    // GPU가 늦으면 고리가 차고 나머지 판은 버린다.
    bench.graphs.device.HoldCompletions(true);
    for (uint32 frame = 0; frame < 10; ++frame) {
        REQUIRE(bench.Frame(id));
    }

    CHECK(bench.graphs.device.LiveReadbacks() == ReadbackRingSize);
    bench.graphs.device.HoldCompletions(false);
    bench.graphs.device.CompleteAll();
    REQUIRE(bench.Frame(id));
    CHECK(bench.graphs.device.LiveReadbacks() == 1);
    CHECK(bench.textures.System().CleanFeedbackCount(GpuScene) == ReadbackRingSize);

    bench.graphs.device.SetReadbackWaitError(ErrorCode::Destroyed);
    REQUIRE(bench.Frame(id));
    bench.graphs.device.SetReadbackWaitError(ErrorCode::None);
    bench.graphs.device.SetReadbackError(ErrorCode::OutOfMemory);
    REQUIRE(bench.Frame(id));
    REQUIRE(bench.Frame(id));
    CHECK(bench.graphs.device.LiveReadbacks() == 0);
    bench.graphs.device.SetReadbackError(ErrorCode::None);
    REQUIRE(bench.Frame(id));
    CHECK(bench.graphs.device.LiveReadbacks() == 1);
}

TEST(VirtualTextureGpu_FeedbackRowsFollowTheViews) {
    Bench bench;
    REQUIRE(bench.opened);
    RecordingProducer producer(bench.graphs.allocator);
    const VirtualTextureId id = bench.Add(producer);
    REQUIRE(bench.Frame(id));
    const IntVec2 views[] = {IntVec2(33, 17), IntVec2(64, 16), IntVec2(16, 16)};
    REQUIRE(bench.Frame(id, views));
    CHECK(bench.textures.Feedback(GpuScene, 0).constants.virtualTextureFeedbackPlace.x == 0);
    CHECK(bench.textures.Feedback(GpuScene, 1).constants.virtualTextureFeedbackPlace.x == 2);
    CHECK(bench.textures.Feedback(GpuScene, 2).constants.virtualTextureFeedbackPlace.x == 3);
    CHECK(bench.textures.Feedback(GpuScene, 3).board.IsNull());
    CHECK(bench.textures.Feedback(GpuOtherScene, 0).board.IsNull());

    // 크기가 0인 view는 자리를 받지 않고, 남의 자리에도 적지 않는다.
    const IntVec2 skipped[] = {IntVec2(0, 0), IntVec2(33, 17), IntVec2(0, 16), IntVec2(16, 16)};
    REQUIRE(bench.Frame(id, skipped));
    CHECK(bench.textures.Feedback(GpuScene, 0).board.IsNull());
    CHECK(bench.textures.Feedback(GpuScene, 0).constants.virtualTextureFeedbackSelection.x == 0);
    CHECK(bench.textures.Feedback(GpuScene, 1).constants.virtualTextureFeedbackPlace.x == 0);
    CHECK(bench.textures.Feedback(GpuScene, 2).board.IsNull());
    CHECK(bench.textures.Feedback(GpuScene, 3).constants.virtualTextureFeedbackPlace.x == 2);
    const IntVec2 none[] = {IntVec2(0, 0), IntVec2(0, 0)};
    REQUIRE(bench.Frame(id, none));
    CHECK(bench.textures.Feedback(GpuScene, 0).board.IsNull());
    CHECK(bench.graphs.device.ValidationErrorCount() == 0);

    // 판이 장치의 한도를 넘으면 칸 하나가 맡는 화면이 넓어진다: 64 / 5 = 12칸.
    bench.graphs.device.MutableCaps().limits.textureSize2D = 64;
    const IntVec2 wide[] = {IntVec2(300, 200)};
    CHECK(bench.textures.FeedbackLap(GpuScene) == 16 * 16);
    REQUIRE(bench.Frame(id, wide));
    CHECK(bench.feedback.constants.virtualTextureFeedbackSelection.x == 32);
    CHECK(bench.textures.FeedbackLap(GpuScene) == 32 * 32);
    CHECK(bench.textures.FeedbackLap(GpuOtherScene) == 16 * 16);
}

TEST(VirtualTextureGpu_ResizesThePool) {
    Bench bench;
    REQUIRE(bench.opened);
    RecordingProducer producer(bench.graphs.allocator);
    const VirtualTextureId id = bench.Add(producer);
    REQUIRE(bench.Frame(id));
    REQUIRE(bench.Frame(id));
    REQUIRE(bench.binding.ready);
    VirtualTextureSettings settings = bench.textures.Settings();
    settings.poolSizeMegabytes = 4;
    bench.textures.SetSettings(settings);
    REQUIRE(bench.Frame(id));
    CHECK(!bench.binding.ready);
    CHECK(bench.textures.PoolStatistics(0).tiles.x == 42);
    CHECK(producer.pages.Size() == 2);
    REQUIRE(bench.Frame(id));
    CHECK(bench.binding.ready);
    CHECK(bench.binding.constants.pool.x == 1.0f / (42.0f * 24.0f));
}

TEST(VirtualTextureGpu_KeepsThePoolWhenTheNewSizeDoesNotFit) {
    Bench bench;
    REQUIRE(bench.opened);
    VirtualTextureSettings settings = bench.textures.Settings();
    settings.poolSizeMegabytes = 4;
    settings.budget.lockedPages = 1024;
    bench.textures.SetSettings(settings);
    RecordingProducer producer(bench.graphs.allocator);
    // 페이지 1024개를 잠근다. 1 MB의 타일 441개에는 들어가지 않는다.
    const VirtualTextureId id = bench.Add(producer, 32, 0);
    REQUIRE(bench.Frame(id));
    settings.poolSizeMegabytes = 1;
    bench.textures.SetSettings(settings);
    REQUIRE(bench.Frame(id));
    CHECK(bench.binding.ready);
    CHECK(bench.textures.PoolStatistics(0).tiles.x == 42);
    CHECK(producer.pages.Size() == 1024);
}

// 메모리가 모자라 바꾸지 못한 크기는 다음 프레임에 다시 시도한다.
TEST(VirtualTextureGpu_RetriesAPoolSizeAfterRunningOutOfMemory) {
    Bench bench;
    REQUIRE(bench.opened);
    RecordingProducer producer(bench.graphs.allocator);
    const VirtualTextureId id = bench.Add(producer);
    REQUIRE(bench.Frame(id));
    VirtualTextureSettings settings = bench.textures.Settings();
    settings.poolSizeMegabytes = 4;
    bench.textures.SetSettings(settings);
    bench.textureMemory.FailOnAttempt(1);
    REQUIRE(bench.Frame(id));
    bench.textureMemory.DisableFailure();
    CHECK(bench.textures.PoolStatistics(0).tiles.x == static_cast<int32>(PoolSide));
    CHECK(bench.binding.ready);
    REQUIRE(bench.Frame(id));
    CHECK(bench.textures.PoolStatistics(0).tiles.x == 42);
}

TEST(VirtualTextureGpu_FreesPoolsNobodyUses) {
    Bench bench;
    REQUIRE(bench.opened);
    RecordingProducer producer(bench.graphs.allocator);
    const VirtualTextureId id = bench.Add(producer);
    REQUIRE(bench.Frame(id));
    bench.textures.Remove(id, bench.retired);
    CHECK(!bench.textures.System().Contains(id));
    bench.textures.Remove(id, bench.retired);
    const usize retired = bench.retired.Size();
    for (uint32 frame = 0; frame < 59; ++frame) {
        REQUIRE(bench.Frame(id));
    }

    CHECK(bench.textures.PoolCount() == 1);
    REQUIRE(bench.Frame(id));
    CHECK(bench.textures.PoolCount() == 0);
    CHECK(bench.retired.Size() == retired + 1);
}

// 한 그래프에서 장면을 하나씩 끝낸다. 장면의 생산자와 테이블은 그 장면의 차례에만 돈다.
TEST(VirtualTextureGpu_DrawsScenesOneAfterAnother) {
    Bench bench;
    REQUIRE(bench.opened);
    RecordingProducer first(bench.graphs.allocator);
    RecordingProducer second(bench.graphs.allocator);
    const VirtualTextureId a = bench.Add(first);
    const VirtualTextureId b = bench.Add(second, 4, 2, GpuOtherScene);
    for (uint32 step = 0; step < 2; ++step) {
        RenderGraph graph(bench.graphs.Next());
        const SceneGpuFrame frame{bench.graphs.device, bench.graphs.handles, graph,
                                  bench.cache,         bench.shaders.set,    bench.retired,
                                  bench.graphs.frame};
        bench.textures.BeginFrame(frame);
        bench.textures.Update(GpuScene, frame.number);
        REQUIRE(bench.textures.AddPasses(frame, GpuScene).IsOk());
        CHECK(first.calls == 1 && second.calls == step);
        const uint32 passes = graph.PassCount();
        // 둘째 장면은 고르기 전이라 할 일이 없다.
        REQUIRE(bench.textures.AddPasses(frame, GpuOtherScene).IsOk());
        CHECK(graph.PassCount() == passes);
        const auto early = bench.textures.Binding(frame, a);
        CHECK(early.IsOk() && early.Value().ready == (step == 1));

        bench.textures.Update(GpuOtherScene, frame.number);
        REQUIRE(bench.textures.AddPasses(frame, GpuOtherScene).IsOk());
        CHECK(first.calls == 1 && second.calls == 1);
        const auto late = bench.textures.Binding(frame, b);
        CHECK(late.IsOk() && late.Value().ready == (step == 1));
        REQUIRE(graph.Execute().IsOk());
        bench.textures.Complete(true);
    }
}

// 장면 하나의 실패는 그 장면의 것만 버린다. 먼저 그렸든 나중에 그렸든 같다.
TEST(VirtualTextureGpu_AFailedSceneKeepsTheOthers) {
    for (const bool failsFirst : {true, false}) {
        Bench bench;
        REQUIRE(bench.opened);
        RecordingProducer kept(bench.graphs.allocator);
        RecordingProducer failed(bench.graphs.allocator);
        const RenderSceneId scenes[2] = {GpuScene, GpuOtherScene};
        const RenderSceneId& bad = scenes[failsFirst ? 0 : 1];
        const VirtualTextureId good = bench.Add(kept, 4, 2, scenes[failsFirst ? 1 : 0]);
        const VirtualTextureId spoiled = bench.Add(failed, 4, 2, bad);
        bool isGoodShown = false;
        bool isSpoiledShown = false;
        const auto frame = [&](bool fails) noexcept {
            RenderGraph graph(bench.graphs.Next());
            const SceneGpuFrame gpu{bench.graphs.device, bench.graphs.handles, graph,
                                    bench.cache,         bench.shaders.set,    bench.retired,
                                    bench.graphs.frame};
            bench.textures.BeginFrame(gpu);
            for (const RenderSceneId& scene : scenes) {
                bench.textures.Update(scene, gpu.number);
                CHECK(bench.textures.AddPasses(gpu, scene).IsOk());
                if (fails && scene == bad) {
                    bench.textures.Fail(scene);
                }
            }

            isGoodShown = bench.textures.Binding(gpu, good).Value().ready;
            isSpoiledShown = bench.textures.Binding(gpu, spoiled).Value().ready;
            const bool executed = graph.Execute().IsOk();
            bench.textures.Complete(executed);
            CHECK(executed);
        };
        frame(true);
        CHECK(kept.calls == 1 && failed.calls == 1);
        CHECK(bench.textures.System().IsReady(good) && !bench.textures.System().IsReady(spoiled));
        frame(false);
        CHECK(isGoodShown && !isSpoiledShown);
        CHECK(kept.calls == 1 && failed.calls == 2);
        // 준비된 뒤에 실패한 프레임에도 묶지 않는다. 고칠 것이 없었으므로 다시 그리지는 않는다.
        frame(true);
        CHECK(isGoodShown && !isSpoiledShown);
        frame(false);
        CHECK(isGoodShown && isSpoiledShown);
        CHECK(kept.calls == 1 && failed.calls == 2);
    }
}

// 장치가 거부한 파이프라인은 다시 만들지 않고 한 번만 알린다. 메모리가 모자랐던 것은 다시 해 본다.
TEST(VirtualTextureGpu_RemembersARejectedPipeline) {
    Bench bench;
    REQUIRE(bench.opened);
    render::testing::CapturedLogs captured;
    LogInstallScope installed(captured.logs);
    RenderGraph graph(bench.graphs.Next());
    const SceneGpuFrame frame{bench.graphs.device, bench.graphs.handles, graph,
                              bench.cache,         bench.shaders.set,    bench.retired,
                              bench.graphs.frame};
    VirtualTextureGpu closed(bench.graphs.allocator);
    CHECK(closed.OpenPipeline(frame).Error() == ErrorCode::NotReady);
    test::NFailAllocator memory(bench.graphs.allocator);
    PipelineCache poorCache(memory, bench.graphs.device);
    const SceneGpuFrame poor{bench.graphs.device, bench.graphs.handles, graph,
                             poorCache,           bench.shaders.set,    bench.retired,
                             bench.graphs.frame};
    memory.FailOnAttempt(1);
    CHECK(bench.textures.OpenPipeline(poor).Error() == ErrorCode::OutOfMemory);
    CHECK(captured.CountAll(LogLevel::Error) == 0);
    bench.graphs.device.SetPipelineFailure(true);
    CHECK(bench.textures.OpenPipeline(frame).Error() == ErrorCode::DependencyFailed);
    bench.graphs.device.SetPipelineFailure(false);
    CHECK(bench.textures.OpenPipeline(frame).Error() == ErrorCode::DependencyFailed);
    CHECK(captured.CountAll(LogLevel::Error) == 1);
    // 캐시도 거절을 기억하므로 함께 비운다.
    bench.cache.Clear();
    REQUIRE(bench.textures.Open(bench.shaders.set).IsOk());
    CHECK(bench.textures.OpenPipeline(frame).IsOk());
    bench.graphs.device.SetPipelineFailure(true);
    CHECK(bench.textures.OpenPipeline(frame).IsOk());
}

TEST(VirtualTextureGpu_RemovesOnlyOneScene) {
    Bench bench;
    REQUIRE(bench.opened);
    RecordingProducer producer(bench.graphs.allocator);
    const VirtualTextureId id = bench.Add(producer);
    const VirtualTextureId other = bench.Add(producer, 4, 2, GpuOtherScene);
    for (uint32 frame = 0; frame < 4; ++frame) {
        REQUIRE(bench.Frame(id));
    }

    REQUIRE(bench.graphs.device.LiveReadbacks() > 0);
    bench.textures.RemoveScene(bench.graphs.device, GpuScene, bench.retired);
    CHECK(bench.graphs.device.LiveReadbacks() == 0);
    CHECK(!bench.textures.System().Contains(id));
    CHECK(bench.textures.System().Contains(other));
    CHECK(bench.textures.Feedback(GpuScene, 0).board.IsNull());
    REQUIRE(bench.Frame(id));
    CHECK(!bench.binding.ready);
}

} // namespace virtual_texture_gpu_tests_file
