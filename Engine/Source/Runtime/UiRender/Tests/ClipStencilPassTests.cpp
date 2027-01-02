#include "UiRenderTestBench.h"

#include <Base/InitializerList.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/UniquePtr.h>
#include <RenderGraph/GraphResourcePool.h>
#include <RenderGraph/RenderGraph.h>
#include <TestSupport/Test.h>
#include <UiCore/DrawBatch.h>
#include <UiCore/GlassPaint.h>
#include <UiCore/PaintList.h>
#include <UiCore/Rendering/UiDrawBuffer.h>
#include <UiRender/LaneUiRenderer.h>

// 회전 clip(stencil clip zone)을 그리는 렌더러 시험이다(Docs/Design/UiToolkit 45.7절 SH-F4b — UE
// stencil clipping zone). 기록 장치가 pass마다 깊이 attachment와 그리기마다 stencil 상태·기준
// 값을 남기므로, zone 쓰기 순서(Replace → IncrementSaturate → Equal)와 maskingId, 넘침 재시작, 창
// 중간 텍스처 경로, 변형 파이프라인 수명을 단언한다.

namespace rocks::ui {

namespace {

using StencilDevice = render::testing::RecordingDevice;

constexpr graphics::PixelFormat ClipStencilFormat = graphics::PixelFormat::D24UnormS8Uint;
// 창 묶음 하나의 stencil 변형 수다: 그리기 종류 열다섯 x (Ignore, Equal), zone 쓰기 둘, 복사 둘.
constexpr uint64 StencilVariantPipelines = 15 * 2 + 2 + 2;
constexpr float StencilCosine = 0.8660254f;
constexpr float StencilSine = 0.5f;
constexpr LinearColor StencilWhite{1, 1, 1, 1};

TraceScopeName StencilSceneClearName("StencilSceneClear");

// 30도 회전한 패널이다.
Geometry StencilPanel(Vec2 origin) noexcept {
    return Geometry::Root(
        {12, 6}, {StencilCosine, StencilSine, -StencilSine, StencilCosine, origin.x, origin.y});
}

// 깊이·stencil 능력을 준 기록 장치다(D24UnormS8Uint를 고른다).
void GiveStencilCaps(StencilDevice& device) noexcept {
    device.SetPixelFormatCaps(graphics::PixelFormatCaps::DepthStencil |
                              graphics::PixelFormatCaps::RenderTarget |
                              graphics::PixelFormatCaps::Sampled);
}

// 그리기 상태 [from, 끝)에서 pass 깊이 형식과 파이프라인 깊이 형식이 다른 그리기 수다(Vulkan·Metal
// 에서 잘못인 그리기).
usize DepthMismatches(const StencilDevice& device, usize from = 0) noexcept {
    usize count = 0;
    const auto states = device.DrawDepthStates();
    for (usize index = from; index < states.Size(); ++index) {
        count += states[index].passDepthFormat != states[index].pipelineDepthFormat ? 1 : 0;
    }

    return count;
}

// [from, 끝) 그리기 가운데 stencil 연산이 operation(쓰기)이거나 compare가 Equal(시험)인 그리기의
// 기준 값을 차례로 모은다.
Array<uint32> StencilReferences(
    Allocator& allocator, const StencilDevice& device, usize from, bool equal,
    graphics::StencilOperation operation = graphics::StencilOperation::Replace) noexcept {
    Array<uint32> references(allocator);
    const auto states = device.DrawDepthStates();
    for (usize index = from; index < states.Size(); ++index) {
        const auto& state = states[index];
        const bool match =
            state.stencilTest &&
            (equal ? state.compare == graphics::CompareFunction::Equal && state.colorWrite
                   : state.passOperation == operation && !state.colorWrite);
        if (match) {
            (void)references.TryPushBack(state.stencilReference);
        }
    }

    return references;
}

bool SameValues(const Array<uint32>& values, std::initializer_list<uint32> expected) noexcept {
    if (values.Size() != expected.size()) {
        return false;
    }

    usize index = 0;
    for (const uint32 value : expected) {
        if (values[index++] != value) {
            return false;
        }
    }

    return true;
}

// [from, 끝) pass 가운데 깊이 attachment가 있는 pass의 stencil load다.
Array<graphics::LoadAction> StencilLoads(Allocator& allocator, const StencilDevice& device,
                                         usize from) noexcept {
    Array<graphics::LoadAction> loads(allocator);
    const auto passes = device.PassDepthTargets();
    for (usize index = from; index < passes.Size(); ++index) {
        if (passes[index].format != graphics::PixelFormat::Unknown) {
            (void)loads.TryPushBack(passes[index].stencilLoad);
        }
    }

    return loads;
}

// 스왑 체인 pass 하나의 시작 동작과 부호화다.
struct SwapChainPass {
    graphics::LoadAction load = graphics::LoadAction::Clear;
    graphics::SwapChainEncoding encoding = graphics::SwapChainEncoding::Srgb;
};

// [from, 끝) 기록의 스왑 체인 pass다.
Array<SwapChainPass> SwapChainPasses(Allocator& allocator, const StencilDevice& device,
                                     usize from) noexcept {
    Array<SwapChainPass> passes(allocator);
    const auto calls = device.Calls();
    for (usize index = from; index < calls.Size(); ++index) {
        if (calls[index].op == StencilDevice::Op::BeginFrame) {
            (void)passes.TryPushBack({StencilDevice::SwapChainPassLoad(calls[index].value),
                                      StencilDevice::SwapChainPassEncoding(calls[index].value)});
        }
    }

    return passes;
}

// 손으로 만든 사각형 명령과 zone 목록이다(넘침·교대 소모처럼 목록을 정확히 고르는 시험).
struct ZoneQuadBatch {
    explicit ZoneQuadBatch(Allocator& allocator) noexcept
        : vertices(allocator), indices(allocator), commands(allocator), zones(allocator) {
    }

    // 대상 전체를 덮는 사각형 zone count개를 붙이고 그 첫 번호를 돌려준다.
    uint32 AddZones(uint32 count, Vec2 size) noexcept {
        const uint32 first = static_cast<uint32>(zones.Size());
        for (uint32 zone = 0; zone < count; ++zone) {
            ok = ok && zones.TryPushBack({{0, 0}, {size.x, 0}, {0, size.y}, size});
        }

        return first;
    }

    // rect 사각형 명령 하나를 붙인다(zoneCount가 0이면 scissor만). operation이 BlurBackdrop이면
    // blurStrength 세기의 배경 흐림 명령이다(구간을 나눈다).
    void AddQuad(Box2<float> rect, uint32 zoneFirst, uint32 zoneCount,
                 PaintOperation operation = PaintOperation::Draw,
                 float blurStrength = 0.0f) noexcept {
        const uint32 base = static_cast<uint32>(vertices.Size());
        const Vec2 corners[] = {
            rect.min, {rect.max.x, rect.min.y}, {rect.min.x, rect.max.y}, rect.max};
        for (const Vec2 corner : corners) {
            ok = ok && vertices.TryPushBack({corner, {0, 0}, StencilWhite});
        }

        DrawCommand command;
        command.firstIndex = static_cast<uint32>(indices.Size());
        command.indexCount = 6;
        command.hasClip = true;
        command.clip = rect;
        command.clipZoneFirst = zoneFirst;
        command.clipZoneCount = zoneCount;
        command.operation = operation;
        command.blurStrength = blurStrength;
        for (const uint32 index : {0u, 1u, 2u, 2u, 1u, 3u}) {
            ok = ok && indices.TryPushBack(base + index);
        }

        ok = ok && commands.TryPushBack(command);
    }

    UiFrameBatch Frame() const noexcept {
        UiFrameBatch frame;
        frame.vertices = vertices.View();
        frame.indices = indices.View();
        frame.commands = commands.View();
        frame.clipZones = zones.View();
        return frame;
    }

    Array<DrawVertex> vertices;
    Array<uint32> indices;
    Array<DrawCommand> commands;
    Array<ClipZone> zones;
    bool ok = true;
};

UiFrameBatch FrameOf(const DrawBatch& batch) noexcept {
    UiFrameBatch frame;
    frame.vertices = batch.Vertices();
    frame.indices = batch.Indices();
    frame.commands = batch.Commands();
    frame.glass = batch.Glass();
    frame.clipZones = batch.ClipZones();
    return frame;
}

// 창 대상 하나를 직접 그리는 프레임이다. load가 Load면 앞에 스왑 체인을 지우는 장면 pass를 둔다.
struct StencilFrame {
    UiLaneRenderer* renderer = nullptr;
    render::GraphResourcePool* pool = nullptr;
    UiFrameTarget target;
    render::GraphLoadAction load = render::GraphLoadAction::Clear;
    ErrorCode* result = nullptr;
};

} // namespace

} // namespace rocks::ui

ROCKS_LANE_TRANSFERABLE(rocks::ui::StencilFrame);

namespace rocks::ui {

namespace {

void RenderStencilFrame(render::RenderFrameContext& context, StencilFrame& frame) noexcept {
    render::RenderGraph graph(render::MakeRenderGraphDesc(context, *frame.pool));
    if (frame.load == render::GraphLoadAction::Load) {
        render::GraphPassAccesses accesses(graph);
        accesses.SwapChainTarget(frame.renderer->WindowSwapChain(frame.target.window),
                                 render::GraphLoadAction::Clear, {0, 0, 0, 1});
        auto added = graph.AddPass(StencilSceneClearName, render::GraphPassKind::Raster,
                                   render::GraphPassFlags::HasSideEffects, accesses,
                                   [](render::GraphPassContext&) noexcept {});
        if (!added) {
            *frame.result = added.Error();
            return;
        }
    }

    auto done = frame.renderer->AddPasses(graph, context, frame.target, frame.load);
    if (done) {
        done = graph.Execute();
    }

    *frame.result = done ? ErrorCode::None : done.Error();
}

// 시험 셰이더 집합으로 연 bench와 창 하나다.
struct StencilBench {
    // noDepthFormat은 깊이·stencil 능력을 뺄 형식 하나다(대체 형식 선택 시험).
    explicit StencilBench(
        graphics::PixelFormat windowFormat = testing::SurfaceFormat, bool stencilCaps = true,
        graphics::PixelFormat noDepthFormat = graphics::PixelFormat::Unknown) noexcept
        : types(bench.allocator),
          shaders(bench.allocator, bench.device, types.registry, &testing::FillUiLayout),
          pool(bench.allocator, bench.device) {
        if (stencilCaps) {
            GiveStencilCaps(bench.device);
        }

        if (noDepthFormat != graphics::PixelFormat::Unknown) {
            bench.device.OverridePixelFormatCaps(noDepthFormat,
                                                 graphics::PixelFormatCaps::RenderTarget |
                                                     graphics::PixelFormatCaps::Sampled);
        }

        ready = types.ready && shaders.ready && bench.Start() &&
                bench.laneRenderer.Open(bench.device, shaders.set, windowFormat).IsOk();
        if (ready) {
            auto made = UniquePtr<LaneUiRenderer>::TryMake(bench.allocator, bench.allocator,
                                                           bench.lane, bench.laneRenderer);
            ready = made.IsOk();
            if (ready) {
                renderer = Move(made.Value());
            }
        }

        if (ready) {
            UiWindowSurfaceDesc desc;
            desc.nativeWindow = &fakeNativeWindow;
            desc.width = Width;
            desc.height = Height;
            auto made = renderer->CreateWindowSurface(desc);
            ready = made && bench.Settle();
            if (made) {
                window = made.Value();
            }
        }
    }

    ~StencilBench() noexcept {
        if (renderer) {
            (void)renderer->DestroyWindowSurface(window);
            (void)bench.Settle();
            renderer.Reset();
        }

        pool.Clear();
        bench.laneRenderer.Close(bench.device);
        (void)bench.lane.Shutdown();
    }

    // batch를 창에 그린다(load가 Load면 앞 장면 pass 뒤에 잇는다).
    ErrorCode Draw(const UiFrameBatch& batch,
                   render::GraphLoadAction load = render::GraphLoadAction::Clear) noexcept {
        ErrorCode result = ErrorCode::NotReady;
        auto ticket = bench.lane.BeginFrame();
        if (!ticket) {
            return ticket.Error();
        }

        StencilFrame frame;
        frame.renderer = &bench.laneRenderer;
        frame.pool = &pool;
        frame.target.window = window;
        frame.target.width = Width;
        frame.target.height = Height;
        frame.target.batch = batch;
        frame.load = load;
        frame.result = &result;
        if (auto submitted =
                bench.lane.SubmitFrame(Move(ticket.Value()), Move(frame), &RenderStencilFrame);
            !submitted) {
            return submitted.Error();
        }

        return bench.Settle() ? result : ErrorCode::NotReady;
    }

    static constexpr uint32 Width = 32;
    static constexpr uint32 Height = 16;

    testing::LaneBench bench;
    testing::UiShaderRegistry types;
    render::testing::RegistryShaderSet shaders;
    render::GraphResourcePool pool;
    UniquePtr<LaneUiRenderer> renderer;
    int fakeNativeWindow = 0;
    UiWindowSurfaceId window{};
    bool ready = false;
};

// 회전 clip 안의 상자 하나(zone 명령)와 clip 밖 상자 하나(zone 없는 명령)다.
Result<void> BuildRotatedBoxes(DrawBatch& batch, Allocator& allocator) noexcept {
    PaintList list(allocator);
    const Geometry panel = StencilPanel({10, 2});
    if (auto pushed = list.PushClip(panel); !pushed) {
        return pushed;
    }

    if (auto added = list.TryAddBox({panel, StencilWhite, 0}); !added) {
        return added;
    }

    list.PopClip();
    if (auto added =
            list.TryAddBox({Geometry::Root({4, 4}, {1, 0, 0, 1, 26, 10}), StencilWhite, 0});
        !added) {
        return added;
    }

    return batch.Build(list);
}

} // namespace

// 오프스크린 대상: zone 명령이 있는 batch만 깊이·stencil attachment를 붙이고(stencil Clear), zone
// 없는 batch는 붙이지 않는다. stencil pass의 zone 없는 명령도 pass와 같은 깊이 형식 변형으로
// 그린다.
TEST(UiRender_ClipStencilAttachesDepthOnlyToZonedOffscreenPasses) {
    testing::LaneBench bench;
    GiveStencilCaps(bench.device);
    testing::UiShaderRegistry types(bench.allocator);
    REQUIRE(types.ready);
    render::testing::RegistryShaderSet shaders(bench.allocator, bench.device, types.registry,
                                               &testing::FillUiLayout);
    REQUIRE(shaders.ready);
    REQUIRE(bench.Start());
    REQUIRE(bench.laneRenderer.Open(bench.device, shaders.set, testing::SurfaceFormat));
    {
        LaneUiRenderer renderer(bench.allocator, bench.lane, bench.laneRenderer);
        auto target = renderer.CreateRenderTarget(32, 16, UiTextureSampling::Image);
        REQUIRE(target);
        REQUIRE(bench.Settle());

        DrawBatch zoned(bench.allocator);
        REQUIRE(BuildRotatedBoxes(zoned, bench.allocator));
        REQUIRE(zoned.ClipZones().Size() == 1);
        UiDrawBuffer buffer(bench.allocator);
        REQUIRE(buffer.AddOffscreen(target.Value(), 32, 16, {0, 0, 0, 1}, zoned));
        const usize passStart = bench.device.PassDepthTargets().Size();
        const usize drawStart = bench.device.DrawDepthStates().Size();
        REQUIRE(renderer.DrawWindows(buffer));
        REQUIRE(bench.Settle());
        {
            const auto passes = bench.device.PassDepthTargets();
            REQUIRE(passes.Size() == passStart + 1);
            CHECK(!passes[passStart].swapChain);
            CHECK(passes[passStart].format == ClipStencilFormat);
            CHECK(passes[passStart].stencilLoad == graphics::LoadAction::Clear);
            CHECK(passes[passStart].clearStencil == 0);
            // zone 쓰기 하나, Equal 그리기 하나, zone 없는 상자(Ignore 변형) 하나다.
            const auto draws = bench.device.DrawDepthStates();
            REQUIRE(draws.Size() == drawStart + 3);
            CHECK(DepthMismatches(bench.device, drawStart) == 0);
            CHECK(!draws[drawStart + 2].stencilTest);
            CHECK(draws[drawStart + 2].pipelineDepthFormat == ClipStencilFormat);
        }

        DrawBatch plain(bench.allocator);
        PaintList list(bench.allocator);
        REQUIRE(list.TryAddBox({Geometry::Root({4, 4}, {}), StencilWhite, 0}));
        REQUIRE(plain.Build(list));
        UiDrawBuffer second(bench.allocator);
        REQUIRE(second.AddOffscreen(target.Value(), 32, 16, {0, 0, 0, 1}, plain));
        const usize plainStart = bench.device.PassDepthTargets().Size();
        REQUIRE(renderer.DrawWindows(second));
        REQUIRE(bench.Settle());
        const auto passes = bench.device.PassDepthTargets();
        REQUIRE(passes.Size() == plainStart + 1);
        CHECK(passes[plainStart].format == graphics::PixelFormat::Unknown);
        CHECK(DepthMismatches(bench.device) == 0);
        CHECK(bench.device.ValidationErrorCount() == 0);
        CHECK(bench.laneRenderer.Statistics().windowStencilFrames == 0);
        renderer.ReleaseTexture(target.Value());
    }

    REQUIRE(bench.Settle());
    bench.laneRenderer.Close(bench.device);
    REQUIRE(bench.lane.Shutdown());
}

// 창(Clear): zone 프레임은 중간 텍스처(깊이·stencil 붙임)에 그린 뒤 스왑 체인 pass(DontCare)가
// 그것을 복사한다. zone 없는 프레임은 지금처럼 스왑 체인에 바로 그린다(Clear).
TEST(UiRender_ClipStencilWindowFramesDrawThroughATransientTarget) {
    StencilBench stencil;
    REQUIRE(stencil.ready);
    StencilDevice& device = stencil.bench.device;
    Allocator& allocator = stencil.bench.allocator;

    DrawBatch zoned(allocator);
    REQUIRE(BuildRotatedBoxes(zoned, allocator));
    usize passStart = device.PassDepthTargets().Size();
    usize callStart = device.Calls().Size();
    const usize drawStart = device.DrawDepthStates().Size();
    REQUIRE(stencil.Draw(FrameOf(zoned)) == ErrorCode::None);
    {
        const auto passes = device.PassDepthTargets();
        REQUIRE(passes.Size() == passStart + 2);
        CHECK(!passes[passStart].swapChain);
        CHECK(passes[passStart].format == ClipStencilFormat);
        CHECK(passes[passStart + 1].swapChain);
        const auto swaps = SwapChainPasses(allocator, device, callStart);
        REQUIRE(swaps.Size() == 1);
        CHECK(swaps[0].load == graphics::LoadAction::DontCare);
        CHECK(swaps[0].encoding == graphics::SwapChainEncoding::Raw);
        // 마지막 그리기는 깊이 없는 복사(전체화면 삼각형)다.
        const auto draws = device.DrawDepthStates();
        REQUIRE(draws.Size() > drawStart);
        CHECK(draws[draws.Size() - 1].passDepthFormat == graphics::PixelFormat::Unknown);
        CHECK(!draws[draws.Size() - 1].stencilTest);
        CHECK(DepthMismatches(device, drawStart) == 0);
        CHECK(device.CopyPassTargetFormats().IsEmpty());
        // 옮기기 pass는 중간 텍스처(transient)를 읽기 slot에서 내리고 끝낸다.
        const auto calls = device.Calls();
        usize lastTexture = calls.Size();
        for (usize index = callStart; index < calls.Size(); ++index) {
            lastTexture = calls[index].op == StencilDevice::Op::SetTexture ? index : lastTexture;
        }

        REQUIRE(lastTexture < calls.Size());
        CHECK((calls[lastTexture].value & 1) == 0);
    }

    CHECK(stencil.bench.laneRenderer.Statistics().windowStencilFrames == 1);

    DrawBatch plain(allocator);
    PaintList list(allocator);
    REQUIRE(list.TryAddBox({Geometry::Root({4, 4}, {}), StencilWhite, 0}));
    REQUIRE(plain.Build(list));
    passStart = device.PassDepthTargets().Size();
    callStart = device.Calls().Size();
    REQUIRE(stencil.Draw(FrameOf(plain)) == ErrorCode::None);
    const auto passes = device.PassDepthTargets();
    REQUIRE(passes.Size() == passStart + 1);
    CHECK(passes[passStart].swapChain);
    const auto swaps = SwapChainPasses(allocator, device, callStart);
    REQUIRE(swaps.Size() == 1);
    CHECK(swaps[0].load == graphics::LoadAction::Clear);
    CHECK(swaps[0].encoding == graphics::SwapChainEncoding::Raw);
    CHECK(stencil.bench.laneRenderer.Statistics().windowStencilFrames == 1);
    CHECK(device.ValidationErrorCount() == 0);
}

// 창(Load): 앞 pass가 그린 백버퍼를 먼저 배경 칸에 복사하고(스왑 체인 Load pass), 중간 텍스처의
// 첫 구간이 맨 앞에서 그것을 그린다(Ignore 변형 복사 — 깊이 형식이 pass와 같다).
TEST(UiRender_ClipStencilWindowLoadRestoresTheBackbufferFirst) {
    StencilBench stencil(testing::LinearWindow);
    REQUIRE(stencil.ready);
    StencilDevice& device = stencil.bench.device;
    Allocator& allocator = stencil.bench.allocator;

    DrawBatch zoned(allocator);
    REQUIRE(BuildRotatedBoxes(zoned, allocator));
    const usize passStart = device.PassDepthTargets().Size();
    const usize callStart = device.Calls().Size();
    const usize drawStart = device.DrawDepthStates().Size();
    REQUIRE(stencil.Draw(FrameOf(zoned), render::GraphLoadAction::Load) == ErrorCode::None);

    // 장면 Clear, 백버퍼 복사 Load, 중간 텍스처, 옮기기 DontCare다.
    const auto swaps = SwapChainPasses(allocator, device, callStart);
    REQUIRE(swaps.Size() == 3);
    CHECK(swaps[0].load == graphics::LoadAction::Clear);
    CHECK(swaps[0].encoding == graphics::SwapChainEncoding::Srgb);
    CHECK(swaps[1].load == graphics::LoadAction::Load);
    CHECK(swaps[1].encoding == graphics::SwapChainEncoding::Srgb);
    CHECK(swaps[2].load == graphics::LoadAction::DontCare);
    CHECK(swaps[2].encoding == graphics::SwapChainEncoding::Srgb);
    const auto passes = device.PassDepthTargets();
    REQUIRE(passes.Size() == passStart + 4);
    CHECK(passes[passStart + 2].format == ClipStencilFormat);
    CHECK(passes[passStart + 2].stencilLoad == graphics::LoadAction::Clear);
    const auto copies = device.CopyPassTargetFormats();
    REQUIRE(copies.Size() == 1);
    CHECK(copies[0] == testing::LinearWindow);

    // 중간 텍스처 pass의 첫 그리기는 백버퍼 사본 복사(stencil 시험 없음, 같은 깊이 형식)다.
    const auto draws = device.DrawDepthStates();
    REQUIRE(draws.Size() > drawStart);
    CHECK(draws[drawStart].passDepthFormat == ClipStencilFormat);
    CHECK(draws[drawStart].pipelineDepthFormat == ClipStencilFormat);
    CHECK(!draws[drawStart].stencilTest);
    CHECK(draws[drawStart].colorWrite);
    CHECK(DepthMismatches(device, drawStart) == 0);
    CHECK(device.ValidationErrorCount() == 0);
}

// zone 쓰기 순서와 기준 값(UE와 같다): 목록이 직전 zone 명령과 다를 때만 쓰고 — 첫 zone Replace
// (base + 1), 나머지 IncrementSaturate — 그 뒤 명령은 Equal(base + zone 수)이다. A·B·A는 세 번
// 쓰고 base는 목록마다 zone 수만큼 오른다. zone 없는 명령은 stencil을 건드리지 않는다.
TEST(UiRender_ClipStencilWritesZoneListsInOrder) {
    StencilBench stencil;
    REQUIRE(stencil.ready);
    StencilDevice& device = stencil.bench.device;
    Allocator& allocator = stencil.bench.allocator;

    const Vec2 size{static_cast<float>(StencilBench::Width),
                    static_cast<float>(StencilBench::Height)};
    ZoneQuadBatch batch(allocator);
    const uint32 listA = batch.AddZones(1, size);
    const uint32 listB = batch.AddZones(2, size);
    const Box2<float> quad{{2, 2}, {10, 10}};
    batch.AddQuad(quad, listA, 1);
    batch.AddQuad(quad, 0, 0);
    batch.AddQuad(quad, listA, 1);
    batch.AddQuad(quad, listB, 2);
    batch.AddQuad(quad, listA, 1);
    REQUIRE(batch.ok);

    const usize drawStart = device.DrawDepthStates().Size();
    const uint64 listsBefore = stencil.bench.laneRenderer.Statistics().clipZoneLists;
    REQUIRE(stencil.Draw(batch.Frame()) == ErrorCode::None);
    CHECK(stencil.bench.laneRenderer.Statistics().clipZoneLists == listsBefore + 3);
    CHECK(SameValues(StencilReferences(allocator, device, drawStart, false), {1, 2, 4}));
    CHECK(StencilReferences(allocator, device, drawStart, false,
                            graphics::StencilOperation::IncrementSaturate)
              .Size() == 1);
    CHECK(SameValues(StencilReferences(allocator, device, drawStart, true), {1, 1, 3, 4}));
    CHECK(DepthMismatches(device, drawStart) == 0);
    CHECK(device.ValidationErrorCount() == 0);
}

// 넘침(UE와 같다): base + 목록 zone 수가 255면 그대로 쓰고, 255를 넘기면 그 명령에서 구간을 나눠
// stencil Clear로 0부터 다시 센다.
TEST(UiRender_ClipStencilRestartsAfterTheStencilLimit) {
    StencilBench stencil;
    REQUIRE(stencil.ready);
    StencilDevice& device = stencil.bench.device;
    Allocator& allocator = stencil.bench.allocator;

    const Vec2 size{static_cast<float>(StencilBench::Width),
                    static_cast<float>(StencilBench::Height)};
    ZoneQuadBatch batch(allocator);
    const Box2<float> quad{{2, 2}, {10, 10}};
    // 63 x 4 = 252, 다음 셋이 정확히 255, 그 다음 하나가 넘친다.
    constexpr uint32 LongList = 63;
    for (uint32 list = 0; list < 4; ++list) {
        batch.AddQuad(quad, batch.AddZones(LongList, size), LongList);
    }

    batch.AddQuad(quad, batch.AddZones(3, size), 3);
    batch.AddQuad(quad, batch.AddZones(1, size), 1);
    REQUIRE(batch.ok);

    const usize passStart = device.PassDepthTargets().Size();
    const usize drawStart = device.DrawDepthStates().Size();
    REQUIRE(stencil.Draw(batch.Frame()) == ErrorCode::None);
    CHECK(SameValues(StencilReferences(allocator, device, drawStart, true),
                     {63, 126, 189, 252, 255, 1}));
    CHECK(SameValues(StencilReferences(allocator, device, drawStart, false),
                     {1, 64, 127, 190, 253, 1}));
    // 중간 텍스처의 두 구간 모두 stencil Clear다(첫 구간, 재시작).
    const auto loads = StencilLoads(allocator, device, passStart);
    REQUIRE(loads.Size() == 2);
    CHECK(loads[0] == graphics::LoadAction::Clear);
    CHECK(loads[1] == graphics::LoadAction::Clear);
    CHECK(DepthMismatches(device, drawStart) == 0);
    CHECK(device.ValidationErrorCount() == 0);
}

// 유리로 나뉜 다음 구간은 stencil Load이고 maskingId를 이어서 센다. 0으로 되돌려 세면 앞 구간의
// 값(1)이 다음 Equal을 통과해 clip 밖에 그리므로, 둘째 목록의 기준 값은 2여야 한다.
TEST(UiRender_ClipStencilContinuesAcrossGlassSegments) {
    StencilBench stencil;
    REQUIRE(stencil.ready);
    StencilDevice& device = stencil.bench.device;
    Allocator& allocator = stencil.bench.allocator;

    PaintList list(allocator);
    const Geometry first = StencilPanel({6, 1});
    REQUIRE(list.PushClip(first));
    REQUIRE(list.TryAddBox({first, StencilWhite, 0}));
    list.PopClip();
    REQUIRE(list.TryAddGlass(Geometry::Root({16, 8}, {1, 0, 0, 1, 8, 4}), GlassPaint{}, 1));
    const Geometry second = StencilPanel({16, 4});
    REQUIRE(list.PushClip(second));
    REQUIRE(list.TryAddBox({second, StencilWhite, 2}));
    list.PopClip();
    DrawBatch batch(allocator);
    REQUIRE(batch.Build(list));

    const usize passStart = device.PassDepthTargets().Size();
    const usize drawStart = device.DrawDepthStates().Size();
    REQUIRE(stencil.Draw(FrameOf(batch)) == ErrorCode::None);
    const auto loads = StencilLoads(allocator, device, passStart);
    REQUIRE(loads.Size() == 2);
    CHECK(loads[0] == graphics::LoadAction::Clear);
    CHECK(loads[1] == graphics::LoadAction::Load);
    CHECK(SameValues(StencilReferences(allocator, device, drawStart, true), {1, 2}));
    CHECK(SameValues(StencilReferences(allocator, device, drawStart, false), {1, 2}));
    // 유리 합성은 zone 없는 명령이라 stencil pass의 Ignore 변형이다(모든 그리기의 깊이 형식이
    // pass와 같다).
    CHECK(DepthMismatches(device, drawStart) == 0);
    CHECK(device.ValidationErrorCount() == 0);
}

// 변형 파이프라인은 처음 zone을 그릴 때 만들고, 셰이더 교체는 옛 변형을 모두 Retire한 뒤 다음
// zone 프레임에 새 셰이더로 다시 만들며, 닫기는 모두 놓는다.
TEST(UiRender_ClipStencilVariantsFollowShaderReloads) {
    StencilBench stencil;
    REQUIRE(stencil.ready);
    StencilDevice& device = stencil.bench.device;
    Allocator& allocator = stencil.bench.allocator;
    CHECK(device.LivePipelines() == testing::UiOpenPipelineCount);

    DrawBatch zoned(allocator);
    REQUIRE(BuildRotatedBoxes(zoned, allocator));
    REQUIRE(stencil.Draw(FrameOf(zoned)) == ErrorCode::None);
    CHECK(device.LivePipelines() == testing::UiOpenPipelineCount + StencilVariantPipelines);
    // 두 번째 프레임은 다시 만들지 않는다.
    const uint64 created = device.PipelineCreateCalls();
    REQUIRE(stencil.Draw(FrameOf(zoned)) == ErrorCode::None);
    CHECK(device.PipelineCreateCalls() == created);

    render::testing::RegistryShaderSet swapped(allocator, device, stencil.types.registry,
                                               &testing::FillUiLayout);
    REQUIRE(swapped.ready);
    REQUIRE(stencil.bench.laneRenderer.ReloadShaders(device, swapped.set));
    CHECK(device.LivePipelines() == testing::UiOpenPipelineCount);
    REQUIRE(stencil.Draw(FrameOf(zoned)) == ErrorCode::None);
    CHECK(device.LivePipelines() == testing::UiOpenPipelineCount + StencilVariantPipelines);
    CHECK(device.ValidationErrorCount() == 0);
    stencil.bench.laneRenderer.Close(device);
    CHECK(device.LivePipelines() == 0);
}

// 섞는 방법을 고른 명령은 그 블렌드로 그린다. 파이프라인은 처음 그릴 때 한 번 만들고, 회전 clip이
// 있는 pass에서는 pass와 같은 깊이 형식의 변형을 따로 만들며, 셰이더를 바꾸면 다시 만든다
// (Docs/Design/ScreenCanvas 5.3절).
TEST(UiRender_BlendPipelinesAreMadeOnFirstUse) {
    using graphics::BlendFactor;
    StencilBench stencil;
    REQUIRE(stencil.ready);
    StencilDevice& device = stencil.bench.device;
    Allocator& allocator = stencil.bench.allocator;
    const Vec2 size{static_cast<float>(StencilBench::Width),
                    static_cast<float>(StencilBench::Height)};
    ZoneQuadBatch plain(allocator);
    plain.AddQuad({{0, 0}, {8, 8}}, 0, 0);
    plain.AddQuad({{8, 0}, {16, 8}}, 0, 0);
    plain.AddQuad({{16, 0}, {24, 8}}, 0, 0);
    REQUIRE(plain.ok);
    plain.commands[1].blend = PaintBlend::Additive;
    plain.commands[2].blend = PaintBlend::Modulate;
    usize from = device.DrawDepthStates().Size();
    REQUIRE(stencil.Draw(plain.Frame()) == ErrorCode::None);
    CHECK(device.LivePipelines() == testing::UiOpenPipelineCount + 2);
    REQUIRE(device.DrawDepthStates().Size() == from + 3);
    const graphics::ColorTargetBlend normal = device.DrawDepthStates()[from].blend;
    const graphics::ColorTargetBlend additive = device.DrawDepthStates()[from + 1].blend;
    const graphics::ColorTargetBlend modulate = device.DrawDepthStates()[from + 2].blend;
    CHECK((normal.sourceColor == BlendFactor::SourceAlpha &&
           normal.destinationColor == BlendFactor::InverseSourceAlpha));
    // 셰이더가 알파를 곱한 색을 내므로 색은 더하기만 한다. 둘 다 대상의 알파를 바꾸지 않는다.
    CHECK((additive.sourceColor == BlendFactor::One &&
           additive.destinationColor == BlendFactor::One));
    CHECK((modulate.sourceColor == BlendFactor::DestinationColor &&
           modulate.destinationColor == BlendFactor::InverseSourceAlpha));
    for (const graphics::ColorTargetBlend& blend : {additive, modulate}) {
        CHECK((blend.enable && blend.sourceAlpha == BlendFactor::Zero &&
               blend.destinationAlpha == BlendFactor::One));
    }

    const uint64 created = device.PipelineCreateCalls();
    REQUIRE(stencil.Draw(plain.Frame()) == ErrorCode::None);
    CHECK(device.PipelineCreateCalls() == created);

    ZoneQuadBatch zoned(allocator);
    const uint32 zone = zoned.AddZones(1, size);
    zoned.AddQuad({{0, 0}, {8, 8}}, zone, 1);
    zoned.AddQuad({{8, 0}, {16, 8}}, zone, 1);
    zoned.AddQuad({{16, 0}, {24, 8}}, 0, 0);
    REQUIRE(zoned.ok);
    zoned.commands[1].blend = PaintBlend::Additive;
    zoned.commands[2].blend = PaintBlend::Additive;
    from = device.DrawDepthStates().Size();
    REQUIRE(stencil.Draw(zoned.Frame()) == ErrorCode::None);
    CHECK(device.LivePipelines() == testing::UiOpenPipelineCount + 2 + StencilVariantPipelines + 2);
    CHECK(DepthMismatches(device, from) == 0);

    render::testing::RegistryShaderSet swapped(allocator, device, stencil.types.registry,
                                               &testing::FillUiLayout);
    REQUIRE(swapped.ready);
    REQUIRE(stencil.bench.laneRenderer.ReloadShaders(device, swapped.set));
    CHECK(device.LivePipelines() == testing::UiOpenPipelineCount);
    REQUIRE(stencil.Draw(plain.Frame()) == ErrorCode::None);
    CHECK(device.LivePipelines() == testing::UiOpenPipelineCount + 2);
    CHECK(device.ValidationErrorCount() == 0);
    stencil.bench.laneRenderer.Close(device);
    CHECK(device.LivePipelines() == 0);
}

// 한 채널 텍스처는 읽는 방식에 맞는 파이프라인으로 그린다: 회색 그림, 덮임률을 섞는 방법과 함께
// 쓰기, 둥근 상자에 곱하기. 처음 그릴 때 만들고, 섞을 수 없는 표면은 그리지 않는다.
TEST(UiRender_SingleChannelPicturesGetTheirOwnPipelines) {
    StencilBench stencil;
    REQUIRE(stencil.ready);
    StencilDevice& device = stencil.bench.device;
    Allocator& allocator = stencil.bench.allocator;
    LaneUiRenderer renderer(allocator, stencil.bench.lane, stencil.bench.laneRenderer);
    const uint8 pixel[] = {0x80};
    auto picture =
        renderer.CreateTexture({.width = 1, .height = 1, .format = UiTextureFormat::R8}, pixel);
    REQUIRE(picture);
    REQUIRE(stencil.bench.Settle());
    const render::RenderHandle handle = renderer.HandleOf(picture.Value());

    struct Case {
        UiTextureSampling sampling;
        PaintBlend blend = PaintBlend::Translucent;
        bool rounded = false;
        // 이 명령이 새로 만드는 파이프라인 수와 그려지는지다.
        uint32 made = 0;
        bool drawn = true;
    };
    constexpr Case Cases[] = {
        {.sampling = UiTextureSampling::Mask},
        {.sampling = UiTextureSampling::Mask, .blend = PaintBlend::Additive, .made = 1},
        {.sampling = UiTextureSampling::Mask, .rounded = true, .made = 1},
        {.sampling = UiTextureSampling::Grayscale, .made = 1},
        {.sampling = UiTextureSampling::Grayscale, .blend = PaintBlend::Opaque, .made = 1},
        {.sampling = UiTextureSampling::Grayscale, .rounded = true, .made = 1},
        {.sampling = UiTextureSampling::Grayscale},
        {.sampling = UiTextureSampling::Premultiplied,
         .blend = PaintBlend::Additive,
         .drawn = false},
    };
    uint32 live = testing::UiOpenPipelineCount;
    for (const Case& test : Cases) {
        ZoneQuadBatch batch(allocator);
        batch.AddQuad({{0, 0}, {8, 8}}, 0, 0);
        REQUIRE(batch.ok);
        batch.commands[0].resource = picture.Value();
        batch.commands[0].blend = test.blend;
        batch.commands[0].roundedBox = test.rounded;
        const UiFrameTexture textures[] = {{.handle = handle, .sampling = test.sampling}};
        UiFrameBatch frame = batch.Frame();
        frame.textures = textures;
        const usize from = device.DrawDepthStates().Size();
        REQUIRE(stencil.Draw(frame) == ErrorCode::None);
        live += test.made;
        CHECK(device.LivePipelines() == live);
        CHECK(device.DrawDepthStates().Size() == from + (test.drawn ? 1u : 0u));
    }

    CHECK(device.ValidationErrorCount() == 0);
    renderer.ReleaseTexture(picture.Value());
    stencil.bench.laneRenderer.Close(device);
}

// 깊이·stencil 형식이 없는 장치: 회전 clip 명령은 그리지 않고(경계 상자로 그리지 않는다) 수를
// 센다. 나머지 명령은 깊이 없이 그린다.
TEST(UiRender_ClipStencilSkipsZonesWithoutADepthFormat) {
    StencilBench stencil(testing::SurfaceFormat, false);
    REQUIRE(stencil.ready);
    StencilDevice& device = stencil.bench.device;
    Allocator& allocator = stencil.bench.allocator;

    DrawBatch zoned(allocator);
    REQUIRE(BuildRotatedBoxes(zoned, allocator));
    const usize passStart = device.PassDepthTargets().Size();
    const usize drawStart = device.DrawDepthStates().Size();
    REQUIRE(stencil.Draw(FrameOf(zoned)) == ErrorCode::None);
    REQUIRE(stencil.Draw(FrameOf(zoned)) == ErrorCode::None);
    CHECK(stencil.bench.laneRenderer.Statistics().clipZoneCommandsSkipped == 2);
    CHECK(stencil.bench.laneRenderer.Statistics().windowStencilFrames == 0);
    // 프레임마다 zone 없는 상자 하나만 그린다.
    CHECK(device.DrawDepthStates().Size() == drawStart + 2);
    CHECK(StencilLoads(allocator, device, passStart).IsEmpty());
    CHECK(device.LivePipelines() == testing::UiOpenPipelineCount);
    CHECK(device.ValidationErrorCount() == 0);
}

// D24UnormS8Uint가 깊이·stencil 대상이 될 수 없으면 D32FloatS8Uint를 고르고, pass와 모든 변형이
// 그 형식이다.
TEST(UiRender_ClipStencilFallsBackToD32WhenD24IsMissing) {
    StencilBench stencil(testing::SurfaceFormat, true, graphics::PixelFormat::D24UnormS8Uint);
    REQUIRE(stencil.ready);
    StencilDevice& device = stencil.bench.device;
    Allocator& allocator = stencil.bench.allocator;

    DrawBatch zoned(allocator);
    REQUIRE(BuildRotatedBoxes(zoned, allocator));
    const usize passStart = device.PassDepthTargets().Size();
    const usize drawStart = device.DrawDepthStates().Size();
    REQUIRE(stencil.Draw(FrameOf(zoned)) == ErrorCode::None);
    const auto passes = device.PassDepthTargets();
    REQUIRE(passes.Size() == passStart + 2);
    CHECK(passes[passStart].format == graphics::PixelFormat::D32FloatS8Uint);
    CHECK(SameValues(StencilReferences(allocator, device, drawStart, true), {1}));
    CHECK(DepthMismatches(device, drawStart) == 0);
    CHECK(stencil.bench.laneRenderer.Statistics().clipZoneCommandsSkipped == 0);
    CHECK(device.ValidationErrorCount() == 0);
}

// 재시작과 흐림 분할이 만나는 경계다. (1) 재시작 지점이 흐림 명령이면 그 구간이 stencil Clear로
// 시작하고 흐림 합성 그리기가 새 기준 값으로 Equal이다. (2) 끝 복사(다음 사슬 입력)가 있는 범위
// 안에서 재시작하면 끝 복사는 마지막 조각에만 있다.
TEST(UiRender_ClipStencilRestartsAtBlurSplitBoundaries) {
    StencilBench stencil;
    REQUIRE(stencil.ready);
    StencilDevice& device = stencil.bench.device;
    Allocator& allocator = stencil.bench.allocator;

    const Vec2 size{static_cast<float>(StencilBench::Width),
                    static_cast<float>(StencilBench::Height)};
    const Box2<float> quad{{2, 2}, {10, 10}};
    constexpr uint32 LongList = 63;
    constexpr float BlurStrength = 2.0f;
    // [from, 끝) 기록에서 첫 CopyPassTarget 앞의 오프스크린 pass 수다.
    const auto passesBeforeCopy = [&device](usize from) noexcept {
        usize passes = 0;
        const auto calls = device.Calls();
        for (usize index = from; index < calls.Size(); ++index) {
            if (calls[index].op == StencilDevice::Op::CopyPassTarget) {
                return passes;
            }

            passes += calls[index].op == StencilDevice::Op::BeginOffscreen ? 1 : 0;
        }

        return calls.Size();
    };

    {
        // 252까지 채운 뒤 zone 넷인 흐림 명령이 넘친다(재시작 = 분할 지점).
        ZoneQuadBatch batch(allocator);
        for (uint32 list = 0; list < 4; ++list) {
            batch.AddQuad(quad, batch.AddZones(LongList, size), LongList);
        }

        batch.AddQuad(quad, batch.AddZones(4, size), 4, PaintOperation::BlurBackdrop, BlurStrength);
        REQUIRE(batch.ok);

        const usize passStart = device.PassDepthTargets().Size();
        const usize drawStart = device.DrawDepthStates().Size();
        const usize copyStart = device.CopyPassTargetFormats().Size();
        const usize callStart = device.Calls().Size();
        REQUIRE(stencil.Draw(batch.Frame()) == ErrorCode::None);
        const auto loads = StencilLoads(allocator, device, passStart);
        REQUIRE(loads.Size() == 2);
        CHECK(loads[0] == graphics::LoadAction::Clear);
        CHECK(loads[1] == graphics::LoadAction::Clear);
        CHECK(SameValues(StencilReferences(allocator, device, drawStart, true),
                         {63, 126, 189, 252, 4}));
        CHECK(SameValues(StencilReferences(allocator, device, drawStart, false),
                         {1, 64, 127, 190, 1}));
        CHECK(device.CopyPassTargetFormats().Size() == copyStart + 1);
        CHECK(passesBeforeCopy(callStart) == 1);
        CHECK(DepthMismatches(device, drawStart) == 0);
    }

    {
        // 재시작(명령 4)이 끝 복사 범위 [0, 5) 안이다.
        ZoneQuadBatch batch(allocator);
        for (uint32 list = 0; list < 4; ++list) {
            batch.AddQuad(quad, batch.AddZones(LongList, size), LongList);
        }

        batch.AddQuad(quad, batch.AddZones(4, size), 4);
        batch.AddQuad(quad, 0, 0, PaintOperation::BlurBackdrop, BlurStrength);
        REQUIRE(batch.ok);

        const usize passStart = device.PassDepthTargets().Size();
        const usize drawStart = device.DrawDepthStates().Size();
        const usize copyStart = device.CopyPassTargetFormats().Size();
        const usize callStart = device.Calls().Size();
        REQUIRE(stencil.Draw(batch.Frame()) == ErrorCode::None);
        const auto loads = StencilLoads(allocator, device, passStart);
        REQUIRE(loads.Size() == 3);
        CHECK(loads[0] == graphics::LoadAction::Clear);
        CHECK(loads[1] == graphics::LoadAction::Clear);
        CHECK(loads[2] == graphics::LoadAction::Load);
        CHECK(device.CopyPassTargetFormats().Size() == copyStart + 1);
        CHECK(passesBeforeCopy(callStart) == 2);
        CHECK(DepthMismatches(device, drawStart) == 0);
    }

    CHECK(device.ValidationErrorCount() == 0);
}

} // namespace rocks::ui
