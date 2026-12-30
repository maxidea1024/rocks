#include "UiRenderTestBench.h"

#include <Base/InitializerList.h>
#include <Core/Memory/UniquePtr.h>
#include <Graphics/PacedFrameGate.h>
#include <RenderGraph/GraphPassAccesses.h>
#include <RenderGraph/GraphResourcePool.h>
#include <RenderGraph/RenderGraph.h>
#include <TestSupport/Test.h>
#include <UiCore/DrawBatch.h>
#include <UiCore/GlassPaint.h>
#include <UiCore/PaintList.h>
#include <UiRender/LaneUiRenderer.h>

// HDR 창 시험이다(Docs/Design/Renderer 51.8.17절). 기록 장치로 창의 색 공간을 고르는 규칙과 층 합성
// pass를 본다. 픽셀은 Sandbox self-test HdrComposite가 실제 장치로 본다.

namespace rocks::ui {

namespace ui_hdr_window_tests_file {

namespace {

using graphics::SwapChainColorSpace;

constexpr uint32 WindowWidth = 32;
constexpr uint32 WindowHeight = 16;
constexpr graphics::PixelFormat SceneFormat = graphics::PixelFormat::RGBA16Float;

TraceScopeName HdrTestSceneName("HdrTestScene");

// 창 하나를 그리는 방법이다.
enum class DrawMode : uint8 {
    // UI만 있는 창이다.
    UiOnly,
    // 앞 pass가 백버퍼에 그린 창에 이어 그린다.
    OverBackBuffer,
    // 장면 층을 만들어 주고 UI 대상 둘을 쌓은 뒤 합친다.
    Layers,
    // 장면 층만 합친다(UI가 빠진 프레임).
    SceneOnly
};

struct HdrFrame {
    UiLaneRenderer* renderer = nullptr;
    render::GraphResourcePool* pool = nullptr;
    UiFrameTarget target;
    DrawMode mode = DrawMode::UiOnly;
    render::RenderHandle capture{};
    graphics::SwapChainPresentMode presentMode = graphics::SwapChainPresentMode::Direct;
    // Layers·SceneOnly에서 생성 프레임의 장면 층도 준다.
    bool generated = false;
    render::RenderHandle generatedCapture{};
    uint64 inputTime = 0;
    graphics::PacedFrameTicket ticket;
    // 합성한 뒤 그래프를 실패시킨다.
    bool breakGraph = false;
    // 그래프를 실행하지 않고 버린다(FinishWindowFrame도 부르지 않는다).
    bool abandon = false;
    ErrorCode* result = nullptr;
};

} // namespace

} // namespace ui_hdr_window_tests_file

} // namespace rocks::ui

ROCKS_LANE_TRANSFERABLE(rocks::ui::ui_hdr_window_tests_file::HdrFrame);

namespace rocks::ui {

namespace ui_hdr_window_tests_file {

namespace {

Result<void> AddClearPass(render::RenderGraph& graph,
                          const render::GraphPassAccesses& accesses) noexcept {
    auto added = graph.AddPass(HdrTestSceneName, render::GraphPassKind::Raster,
                               render::GraphPassFlags::HasSideEffects, accesses,
                               [](render::GraphPassContext&) noexcept {});
    return added ? Result<void>::Success() : Result<void>::Failure(added.Error());
}

Result<void> AddLayers(render::RenderGraph& graph, render::RenderFrameContext& context,
                       HdrFrame& frame) noexcept {
    UiWindowLayers layers;
    graphics::TextureDesc desc;
    desc.width = WindowWidth;
    desc.height = WindowHeight;
    desc.format = SceneFormat;
    desc.usage = graphics::TextureUsage::RenderTarget;
    for (render::GraphTexture* layer : {&layers.scene, &layers.generated}) {
        if (layer == &layers.generated && !frame.generated) {
            continue;
        }

        auto scene = graph.CreateTexture(desc, "HdrTestSceneLayer");
        if (!scene) {
            return Result<void>::Failure(scene.Error());
        }

        *layer = scene.Value();
        render::GraphPassAccesses accesses(graph);
        accesses.RenderTarget(*layer, render::GraphLoadAction::Clear, {0, 0, 0, 1});
        if (auto cleared = AddClearPass(graph, accesses); !cleared) {
            return cleared;
        }
    }

    if (!frame.generatedCapture.IsNull()) {
        auto capture = graph.ImportTexture(frame.generatedCapture, "HdrTestGeneratedCapture");
        if (!capture) {
            return Result<void>::Failure(capture.Error());
        }

        layers.generatedCapture = capture.Value();
    }

    if (!frame.capture.IsNull()) {
        auto capture = graph.ImportTexture(frame.capture, "HdrTestCapture");
        if (!capture) {
            return Result<void>::Failure(capture.Error());
        }

        layers.capture = capture.Value();
    }

    const uint32 targets = frame.mode == DrawMode::Layers ? 2 : 0;
    for (uint32 index = 0; index < targets; ++index) {
        if (auto added = frame.renderer->AddPasses(graph, context, frame.target,
                                                   render::GraphLoadAction::Clear, &layers);
            !added) {
            return added;
        }
    }

    return frame.renderer->AddWindowComposite(graph, context.Device(), frame.target.window, layers);
}

Result<void> AddFrame(render::RenderGraph& graph, render::RenderFrameContext& context,
                      HdrFrame& frame) noexcept {
    if (frame.mode == DrawMode::UiOnly) {
        return frame.renderer->AddPasses(graph, context, frame.target);
    }

    if (auto updated = frame.renderer->UpdateWindowOutput(frame.target.window, context.Device());
        !updated) {
        return Result<void>::Failure(updated.Error());
    }

    if (frame.mode != DrawMode::OverBackBuffer) {
        return AddLayers(graph, context, frame);
    }

    render::GraphPassAccesses accesses(graph);
    accesses.SwapChainTarget(frame.renderer->WindowSwapChain(frame.target.window),
                             render::GraphLoadAction::Clear, {0, 0, 0, 1});
    if (auto cleared = AddClearPass(graph, accesses); !cleared) {
        return cleared;
    }

    return frame.renderer->AddPasses(graph, context, frame.target, render::GraphLoadAction::Load);
}

void RenderHdrFrame(render::RenderFrameContext& context, HdrFrame& frame) noexcept {
    graphics::Device& device = context.Device();
    const UiWindowSurfaceId window = frame.target.window;
    // 호스트와 같은 차례다. 크기는 늘 같으므로 앞 실패가 남긴 다시 만들기만 일어난다.
    if (auto resized = frame.renderer->ResizeWindowSurface(window, frame.target.width,
                                                           frame.target.height, device);
        !resized) {
        *frame.result = resized.Error();
        return;
    }

    auto mode = frame.renderer->SetWindowPresentMode(window, device, frame.presentMode);
    if (!mode) {
        *frame.result = mode.Error();
        return;
    }

    render::RenderGraph graph(render::MakeRenderGraphDesc(context, *frame.pool));
    auto done = AddFrame(graph, context, frame);
    if (done) {
        done = frame.renderer->SetWindowInputTime(window, device, frame.inputTime);
    }

    if (frame.abandon) {
        *frame.result = done.Error();
        return;
    }

    if (frame.breakGraph) {
        (void)graph.ExportTexture({});
    }

    if (done) {
        done = graph.Execute();
    }

    auto finished =
        frame.renderer->FinishWindowFrame(window, device, done.IsOk(), Move(frame.ticket));
    *frame.result = !done ? done.Error() : finished.Error();
}

graphics::SwapChainDisplay MakeDisplay(bool hdr, float maxNits = 1000.0f) noexcept {
    graphics::SwapChainDisplay display;
    display.hdr = hdr;
    display.maxNits = maxNits;
    return display;
}

UiHdrOutputSettings MakeSettings(UiHdrEncoding encoding = UiHdrEncoding::Hdr10) noexcept {
    UiHdrOutputSettings settings;
    settings.enabled = true;
    settings.encoding = encoding;
    return settings;
}

// 시험 셰이더 집합으로 연 bench와 창 하나, 상자와 유리 하나를 그리는 묶음이다.
struct HdrBench {
    explicit HdrBench(graphics::PixelFormat format = testing::SurfaceFormat) noexcept
        : types(bench.allocator),
          shaders(bench.allocator, bench.device, types.registry, &testing::FillUiLayout),
          pool(bench.allocator, bench.device), boxes(bench.allocator), glass(bench.allocator) {
        REQUIRE(types.ready && shaders.ready && bench.Start());
        REQUIRE(bench.laneRenderer.Open(bench.device, shaders.set, format));
        auto made = UniquePtr<LaneUiRenderer>::TryMake(bench.allocator, bench.allocator, bench.lane,
                                                       bench.laneRenderer);
        REQUIRE(made);
        renderer = Move(made.Value());
        UiWindowSurfaceDesc desc;
        desc.nativeWindow = &fakeNativeWindow;
        desc.width = WindowWidth;
        desc.height = WindowHeight;
        auto surface = renderer->CreateWindowSurface(desc);
        REQUIRE(surface && bench.Settle());
        window = surface.Value();

        PaintList list(bench.allocator);
        REQUIRE(list.TryAddBox({Geometry::Root({8, 8}, {}), {1, 1, 1, 1}, 0}));
        REQUIRE(boxes.Build(list));
        REQUIRE(list.TryAddGlass(Geometry::Root({16, 8}, {}), GlassPaint{}, 1));
        REQUIRE(glass.Build(list));
    }

    ~HdrBench() noexcept {
        CHECK(bench.device.ValidationErrorCount() == 0);
        CHECK(renderer->DestroyWindowSurface(window));
        CHECK(bench.Settle());
        CHECK(!bench.laneRenderer.WindowOutput(window).IsHdr());
        renderer.Reset();
        pool.Clear();
        bench.laneRenderer.Close(bench.device);
        CHECK(bench.device.LivePipelines() == 0);
        CHECK(bench.lane.Shutdown());
    }

    ErrorCode Draw(DrawMode mode, bool withGlass = false,
                   render::RenderHandle capture = {}) noexcept {
        HdrFrame frame;
        frame.mode = mode;
        frame.capture = capture;
        return DrawFrame(Move(frame), withGlass);
    }

    // 표시 쌍에 그린다. 나머지 값은 frame이 정한다.
    ErrorCode DrawPaced(DrawMode mode, HdrFrame frame = {}) noexcept {
        frame.mode = mode;
        frame.presentMode = graphics::SwapChainPresentMode::Paced;
        return DrawFrame(Move(frame), false);
    }

    ErrorCode DrawFrame(HdrFrame frame, bool withGlass) noexcept {
        ErrorCode result = ErrorCode::NotReady;
        auto ticket = bench.lane.BeginFrame();
        if (!ticket) {
            return ticket.Error();
        }

        const DrawBatch& batch = withGlass ? glass : boxes;
        frame.renderer = &bench.laneRenderer;
        frame.pool = &pool;
        frame.target.window = window;
        frame.target.width = WindowWidth;
        frame.target.height = WindowHeight;
        frame.target.batch.vertices = batch.Vertices();
        frame.target.batch.indices = batch.Indices();
        frame.target.batch.commands = batch.Commands();
        frame.target.batch.glass = batch.Glass();
        frame.result = &result;
        if (auto submitted =
                bench.lane.SubmitFrame(Move(ticket.Value()), Move(frame), &RenderHdrFrame);
            !submitted) {
            return submitted.Error();
        }

        return bench.Settle() ? result : ErrorCode::NotReady;
    }

    bool Draws(DrawMode mode) noexcept {
        return Draw(mode) == ErrorCode::None;
    }

    // 스왑체인을 다시 만든 수다.
    uint32 Resizes() const noexcept {
        uint32 count = 0;
        for (const testing::RecordingDevice::Call& call : bench.device.Calls()) {
            count += call.op == testing::RecordingDevice::Op::ResizeSwapChain ? 1u : 0u;
        }

        return count;
    }

    SwapChainColorSpace ColorSpace() const noexcept {
        return bench.device.SwapChainColorSpaceOf(bench.laneRenderer.WindowSwapChain(window));
    }

    graphics::PixelFormat LastFormat() const noexcept {
        const auto formats = bench.device.BoundPipelineFormats();
        return formats.IsEmpty() ? graphics::PixelFormat::Unknown : formats[formats.Size() - 1];
    }

    const UiLaneRenderer::Stats& Stats() const noexcept {
        return bench.laneRenderer.Statistics();
    }

    testing::LaneBench bench;
    testing::UiShaderRegistry types;
    render::testing::RegistryShaderSet shaders;
    render::GraphResourcePool pool;
    DrawBatch boxes;
    DrawBatch glass;
    UniquePtr<LaneUiRenderer> renderer;
    int fakeNativeWindow = 0;
    UiWindowSurfaceId window{};
};

} // namespace

// 꺼져 있으면 화면을 묻지도 않고 앞 경로 그대로다. 켜면 화면에 맞춰 스왑체인을 바꾸고 마지막 pass가
// 그 형식으로 합친다. 끄면 sRGB로 돌아온다.
TEST(UiRender_HdrWindowFollowsTheSettings) {
    HdrBench scene;
    scene.bench.device.SetDisplay(MakeDisplay(true), true);
    REQUIRE(scene.Draws(DrawMode::UiOnly));
    CHECK(scene.bench.device.DisplayQueries() == 0);
    CHECK(scene.ColorSpace() == SwapChainColorSpace::Srgb);
    CHECK(scene.Stats().windowComposites == 0);

    REQUIRE(scene.renderer->SetHdrOutput(MakeSettings()));
    const uint64 presents = scene.bench.device.PresentCount();
    REQUIRE(scene.Draws(DrawMode::UiOnly));
    CHECK(scene.ColorSpace() == SwapChainColorSpace::Hdr10);
    CHECK(scene.LastFormat() == graphics::SwapChainFormat(SwapChainColorSpace::Hdr10));
    CHECK(scene.Stats().windowComposites == 1);
    CHECK(scene.bench.device.PresentCount() == presents + 1);
    const UiWindowOutput output = scene.bench.laneRenderer.WindowOutput(scene.window);
    CHECK(output.IsHdr() && output.display.maxNits == 1000.0f);

    REQUIRE(scene.renderer->SetHdrOutput(MakeSettings(UiHdrEncoding::ScRgb)));
    REQUIRE(scene.Draws(DrawMode::UiOnly));
    CHECK(scene.ColorSpace() == SwapChainColorSpace::ScRgb);
    CHECK(scene.LastFormat() == graphics::SwapChainFormat(SwapChainColorSpace::ScRgb));

    REQUIRE(scene.renderer->SetHdrOutput({}));
    REQUIRE(scene.Draws(DrawMode::UiOnly));
    CHECK(scene.ColorSpace() == SwapChainColorSpace::Srgb);
    CHECK(scene.LastFormat() == testing::SurfaceFormat);
    CHECK(scene.Stats().windowComposites == 2);
    CHECK(!scene.bench.laneRenderer.WindowOutput(scene.window).IsHdr());
}

// OS에서 HDR을 끄면 돌아오고, 창이 화면 밖이면 앞 상태를 지킨다.
TEST(UiRender_HdrWindowFollowsTheDisplay) {
    HdrBench scene;
    REQUIRE(scene.renderer->SetHdrOutput(MakeSettings()));
    REQUIRE(scene.Draws(DrawMode::UiOnly));
    CHECK(scene.ColorSpace() == SwapChainColorSpace::Srgb);

    scene.bench.device.SetDisplay(MakeDisplay(true), true);
    scene.bench.laneRenderer.RefreshWindowOutput(scene.window);
    REQUIRE(scene.Draws(DrawMode::UiOnly));
    CHECK(scene.ColorSpace() == SwapChainColorSpace::Hdr10);

    scene.bench.device.SetDisplayQueryError(ErrorCode::NotFound);
    scene.bench.laneRenderer.RefreshWindowOutput(scene.window);
    REQUIRE(scene.Draws(DrawMode::UiOnly));
    CHECK(scene.ColorSpace() == SwapChainColorSpace::Hdr10);

    scene.bench.device.SetDisplayQueryError(ErrorCode::None);
    scene.bench.device.SetDisplay(MakeDisplay(false), false);
    scene.bench.laneRenderer.RefreshWindowOutput(scene.window);
    REQUIRE(scene.Draws(DrawMode::UiOnly));
    CHECK(scene.ColorSpace() == SwapChainColorSpace::Srgb);
    CHECK(!scene.bench.laneRenderer.WindowOutput(scene.window).IsHdr());
}

// 창 크기를 바꾸면 화면을 다시 묻고 색 공간은 그대로다.
TEST(UiRender_HdrWindowAsksAgainAfterResize) {
    HdrBench scene;
    scene.bench.device.SetDisplay(MakeDisplay(true), true);
    REQUIRE(scene.renderer->SetHdrOutput(MakeSettings()));
    REQUIRE(scene.Draws(DrawMode::UiOnly));
    scene.bench.device.SetDisplay(MakeDisplay(true, 600.0f), true);
    // 다른 크기로 갔다가 돌아온다(그리기는 창 크기로 한다).
    REQUIRE(scene.renderer->ResizeWindowSurface(scene.window, WindowWidth * 2, WindowHeight));
    REQUIRE(scene.renderer->ResizeWindowSurface(scene.window, WindowWidth, WindowHeight));
    REQUIRE(scene.Draws(DrawMode::UiOnly));
    CHECK(scene.ColorSpace() == SwapChainColorSpace::Hdr10);
    CHECK(scene.bench.laneRenderer.WindowOutput(scene.window).display.maxNits == 600.0f);
}

// 거절한 창은 SDR로 계속 그린다. 화면이나 설정이 바뀌어야 다시 묻는다.
TEST(UiRender_HdrWindowRemembersARefusal) {
    HdrBench scene;
    scene.bench.device.SetDisplay(MakeDisplay(true), false);
    REQUIRE(scene.renderer->SetHdrOutput(MakeSettings()));
    REQUIRE(scene.Draws(DrawMode::UiOnly));
    CHECK(scene.ColorSpace() == SwapChainColorSpace::Srgb);
    CHECK(scene.Stats().windowComposites == 0);
    CHECK(!scene.bench.laneRenderer.WindowOutput(scene.window).IsHdr());

    // 같은 화면이면 이제 받더라도 묻지 않는다. 거절하며 백버퍼를 잃었을 수 있으므로 다음 프레임이
    // 크기가 같아도 한 번 다시 만든다.
    scene.bench.device.SetDisplay(MakeDisplay(true), true);
    const uint32 resizes = scene.Resizes();
    REQUIRE(scene.Draws(DrawMode::UiOnly));
    REQUIRE(scene.Draws(DrawMode::UiOnly));
    CHECK(scene.Resizes() == resizes + 1);
    CHECK(scene.ColorSpace() == SwapChainColorSpace::Srgb);

    REQUIRE(scene.renderer->SetHdrOutput(MakeSettings(UiHdrEncoding::ScRgb)));
    REQUIRE(scene.Draws(DrawMode::UiOnly));
    CHECK(scene.ColorSpace() == SwapChainColorSpace::ScRgb);
}

// 장면 층 위에 UI 대상 둘을 쌓고 한 번만 합친다. 유리는 두 층을 합친 그림을 읽는다. 갈무리는 SDR
// 형식으로 한 번 더 합친다. UI가 빠진 프레임도 장면을 낸다.
TEST(UiRender_HdrWindowCompositesLayersOnce) {
    HdrBench scene;
    scene.bench.device.SetDisplay(MakeDisplay(true), true);
    REQUIRE(scene.renderer->SetHdrOutput(MakeSettings()));
    auto target =
        scene.renderer->CreateRenderTarget(WindowWidth, WindowHeight, UiTextureSampling::Image);
    REQUIRE(target && scene.bench.Settle());

    const uint64 presents = scene.bench.device.PresentCount();
    REQUIRE(scene.Draws(DrawMode::Layers));
    CHECK(scene.Stats().windowComposites == 1);
    CHECK(scene.Stats().backdropComposites == 0);
    // UI pass 둘과 합성 하나다.
    CHECK(scene.Stats().passesRecorded == 3);
    CHECK(scene.bench.device.PresentCount() == presents + 1);

    REQUIRE(scene.Draw(DrawMode::Layers, true) == ErrorCode::None);
    CHECK(scene.Stats().windowComposites == 2);
    CHECK(scene.Stats().backdropComposites == 2);

    const uint64 before = scene.Stats().passesRecorded;
    REQUIRE(scene.Draw(DrawMode::SceneOnly, false, scene.renderer->HandleOf(target.Value())) ==
            ErrorCode::None);
    CHECK(scene.Stats().passesRecorded == before + 2);
    CHECK(scene.Stats().windowComposites == 3);
    CHECK(scene.LastFormat() == graphics::SwapChainFormat(SwapChainColorSpace::Hdr10));
    scene.renderer->ReleaseTexture(target.Value());

    // HDR 백버퍼에는 UI를 바로 이어 그릴 수 없다.
    CHECK(scene.Draw(DrawMode::OverBackBuffer) == ErrorCode::InvalidArgument);
}

// 층은 SDR 창에도 낼 수 있다(float view). 그때 마지막 형식은 창 형식이다.
TEST(UiRender_HdrLayersReachAStandardWindow) {
    HdrBench scene(testing::LinearWindow);
    REQUIRE(scene.Draws(DrawMode::Layers));
    CHECK(scene.ColorSpace() == SwapChainColorSpace::Srgb);
    CHECK(scene.LastFormat() == testing::LinearWindow);
    CHECK(scene.Stats().windowComposites == 1);
    REQUIRE(scene.Draws(DrawMode::OverBackBuffer));
    CHECK(scene.Stats().windowComposites == 1);
}

// 셰이더 교체는 합성 파이프라인을 놓고, 다음 프레임이 새로 만들어 HDR을 잇는다.
TEST(UiRender_HdrWindowSurvivesShaderReload) {
    HdrBench scene;
    render::testing::RegistryShaderSet swapped(scene.bench.allocator, scene.bench.device,
                                               scene.types.registry, &testing::FillUiLayout);
    REQUIRE(swapped.ready);
    scene.bench.device.SetDisplay(MakeDisplay(true), true);
    REQUIRE(scene.renderer->SetHdrOutput(MakeSettings()));
    const usize fixedPipelines = scene.bench.device.LivePipelines();
    REQUIRE(scene.Draws(DrawMode::UiOnly));
    CHECK(scene.bench.device.LivePipelines() == fixedPipelines + 2);
    REQUIRE(scene.bench.laneRenderer.ReloadShaders(scene.bench.device, swapped.set));
    CHECK(scene.bench.device.LivePipelines() == fixedPipelines);
    REQUIRE(scene.Draws(DrawMode::UiOnly));
    CHECK(scene.bench.device.LivePipelines() == fixedPipelines + 2);
    CHECK(scene.ColorSpace() == SwapChainColorSpace::Hdr10);
    // swapped가 scene보다 먼저 사라진다.
    REQUIRE(scene.bench.laneRenderer.ReloadShaders(scene.bench.device, scene.shaders.set));
}

// 프레임 생성을 켠 창은 SDR이어도 층으로 그리고, 표시 텍스처 두 장을 한 번에 넘긴다. 백버퍼에는
// 그리지 않는다.
TEST(UiRender_PacedWindowPresentsBothImages) {
    HdrBench scene;
    scene.bench.device.SetPacedPresent(true);
    graphics::PacedFrameGate gate;
    const uint64 presents = scene.bench.device.PresentCount();

    // 생성 프레임이 없으면 그린 프레임만 넘긴다. UI pass 둘과 합성 하나다.
    HdrFrame alone;
    alone.inputTime = 70;
    alone.ticket = gate.Begin();
    REQUIRE(scene.DrawPaced(DrawMode::Layers, Move(alone)) == ErrorCode::None);
    REQUIRE(scene.bench.device.PacedPresents().Size() == 1);
    CHECK(!scene.bench.device.PacedPresents()[0].hasGenerated);
    CHECK(!scene.bench.device.PacedPresents()[0].ready.IsNull());
    CHECK(scene.bench.device.PacedPresents()[0].inputTime == 70);
    CHECK(scene.bench.device.PacedPresents()[0].gate == &gate);
    CHECK(gate.Outstanding() == 0);
    CHECK(scene.Stats().passesRecorded == 3);
    CHECK(scene.Stats().generatedComposites == 0);
    CHECK(scene.LastFormat() == graphics::PixelFormat::RGBA8Unorm);

    HdrFrame both;
    both.generated = true;
    REQUIRE(scene.DrawPaced(DrawMode::Layers, Move(both)) == ErrorCode::None);
    REQUIRE(scene.bench.device.PacedPresents().Size() == 2);
    CHECK(scene.bench.device.PacedPresents()[1].hasGenerated);
    // 입력 시각은 프레임마다 새로 준다.
    CHECK(scene.bench.device.PacedPresents()[1].inputTime == 0);
    CHECK(scene.Stats().passesRecorded == 7);
    CHECK(scene.Stats().generatedComposites == 1);
    CHECK(scene.Stats().windowComposites == 2);
    CHECK(scene.bench.device.PresentCount() == presents);
    CHECK(!scene.bench.device.IsPacedFrameAcquired(
        scene.bench.laneRenderer.WindowSwapChain(scene.window)));

    // UI만 있는 창은 스스로 층을 만든다. 앞 pass가 그린 백버퍼는 없으므로 이어 그릴 수 없다.
    REQUIRE(scene.DrawPaced(DrawMode::UiOnly) == ErrorCode::None);
    CHECK(scene.bench.device.PacedPresents().Size() == 3);
    CHECK(scene.DrawPaced(DrawMode::OverBackBuffer) == ErrorCode::InvalidArgument);

    // 끄면 백버퍼로 돌아온다. 입력 시각은 present보다 먼저 장치에 알린다.
    HdrFrame direct;
    direct.mode = DrawMode::Layers;
    direct.inputTime = 90;
    REQUIRE(scene.DrawFrame(Move(direct), false) == ErrorCode::None);
    CHECK(scene.bench.device.PacedPresents().Size() == 3);
    CHECK(scene.bench.device.PresentCount() == presents + 1);
    CHECK(scene.bench.device.PresentInputTime() == 90);
}

// HDR 창은 그 형식의 표시 텍스처에 합친다. 갈무리는 두 프레임을 따로 담는다.
TEST(UiRender_PacedWindowFollowsHdrAndCaptures) {
    HdrBench scene;
    scene.bench.device.SetPacedPresent(true);
    scene.bench.device.SetDisplay(MakeDisplay(true), true);
    REQUIRE(scene.renderer->SetHdrOutput(MakeSettings()));
    auto first =
        scene.renderer->CreateRenderTarget(WindowWidth, WindowHeight, UiTextureSampling::Image);
    auto second =
        scene.renderer->CreateRenderTarget(WindowWidth, WindowHeight, UiTextureSampling::Image);
    REQUIRE(first && second && scene.bench.Settle());

    HdrFrame frame;
    frame.generated = true;
    frame.capture = scene.renderer->HandleOf(first.Value());
    frame.generatedCapture = scene.renderer->HandleOf(second.Value());
    REQUIRE(scene.DrawPaced(DrawMode::SceneOnly, Move(frame)) == ErrorCode::None);
    CHECK(scene.ColorSpace() == SwapChainColorSpace::Hdr10);
    CHECK(scene.LastFormat() == graphics::SwapChainFormat(SwapChainColorSpace::Hdr10));
    // 갈무리 둘과 표시 둘이다.
    CHECK(scene.Stats().passesRecorded == 4);

    // 생성 프레임이 없으면 그 갈무리는 쓰지 않는다.
    HdrFrame alone;
    alone.generatedCapture = scene.renderer->HandleOf(second.Value());
    REQUIRE(scene.DrawPaced(DrawMode::SceneOnly, Move(alone)) == ErrorCode::None);
    CHECK(scene.Stats().passesRecorded == 5);
    scene.renderer->ReleaseTexture(first.Value());
    scene.renderer->ReleaseTexture(second.Value());
}

// 실패하거나 버린 프레임은 내보내지 않고 표시 텍스처와 표를 돌려준다. 다음 프레임은 이어진다.
TEST(UiRender_PacedWindowReturnsUnfinishedFrames) {
    HdrBench scene;
    scene.bench.device.SetPacedPresent(true);
    graphics::PacedFrameGate gate;
    REQUIRE(scene.DrawPaced(DrawMode::SceneOnly) == ErrorCode::None);
    const graphics::SwapChainHandle swapChain =
        scene.bench.laneRenderer.WindowSwapChain(scene.window);

    HdrFrame broken;
    broken.breakGraph = true;
    broken.ticket = gate.Begin();
    CHECK(scene.DrawPaced(DrawMode::SceneOnly, Move(broken)) == ErrorCode::InvalidArgument);
    CHECK(!scene.bench.device.IsPacedFrameAcquired(swapChain));
    CHECK(gate.Outstanding() == 0);

    scene.bench.device.FailNextPacedPresent(ErrorCode::DependencyFailed);
    HdrFrame refused;
    refused.ticket = gate.Begin();
    CHECK(scene.DrawPaced(DrawMode::SceneOnly, Move(refused)) == ErrorCode::DependencyFailed);
    CHECK(!scene.bench.device.IsPacedFrameAcquired(swapChain));
    CHECK(gate.Outstanding() == 0);

    HdrFrame abandoned;
    abandoned.abandon = true;
    abandoned.ticket = gate.Begin();
    CHECK(scene.DrawPaced(DrawMode::SceneOnly, Move(abandoned)) == ErrorCode::None);
    CHECK(scene.bench.device.IsPacedFrameAcquired(swapChain));
    CHECK(gate.Outstanding() == 0);
    // 빌린 채로 남았어도 크기를 바꿀 수 있다.
    REQUIRE(scene.renderer->ResizeWindowSurface(scene.window, WindowWidth * 2, WindowHeight));
    REQUIRE(scene.renderer->ResizeWindowSurface(scene.window, WindowWidth, WindowHeight));
    CHECK(scene.bench.device.PacedPresents().Size() == 1);
    REQUIRE(scene.DrawPaced(DrawMode::SceneOnly) == ErrorCode::None);
    CHECK(scene.bench.device.PacedPresents().Size() == 2);
}

// 장치가 받지 않으면 지금 방식으로 그린다. 껐다 켜야 다시 해 본다.
TEST(UiRender_PacedWindowRemembersARefusal) {
    HdrBench scene;
    const uint64 presents = scene.bench.device.PresentCount();
    const uint32 resizes = scene.Resizes();
    REQUIRE(scene.DrawPaced(DrawMode::Layers) == ErrorCode::None);
    CHECK(scene.bench.device.PresentCount() == presents + 1);
    // 거절한 장치에 남은 스왑체인은 그 프레임에 바로 한 번만 다시 만든다.
    CHECK(scene.Resizes() == resizes + 1);
    scene.bench.device.SetPacedPresent(true);
    REQUIRE(scene.DrawPaced(DrawMode::Layers) == ErrorCode::None);
    CHECK(scene.Resizes() == resizes + 1);
    REQUIRE(scene.DrawPaced(DrawMode::Layers) == ErrorCode::None);
    CHECK(scene.Resizes() == resizes + 1);
    CHECK(scene.bench.device.PacedPresents().IsEmpty());
    REQUIRE(scene.Draws(DrawMode::Layers));
    REQUIRE(scene.DrawPaced(DrawMode::Layers) == ErrorCode::None);
    CHECK(scene.bench.device.PacedPresents().Size() == 1);
}

// 합성 셰이더만 못 쓰는 집합의 layout이다.
bool FillWithoutComposite(const shader::ShaderTypeDesc& type,
                          shader::ShaderBindingLayout& layout) noexcept {
    return type.nameHash == UiHdrCompositePixelType.hash || testing::FillUiLayout(type, layout);
}

// 이미 Paced인 창이 합성 파이프라인을 잃으면 백버퍼에 바로 그린다. 셰이더를 고쳐 다시 읽으면 껐다
// 켜지 않아도 돌아온다.
TEST(UiRender_PacedWindowFallsBackWithoutTheComposite) {
    HdrBench scene;
    render::testing::RegistryShaderSet broken(scene.bench.allocator, scene.bench.device,
                                              scene.types.registry, &FillWithoutComposite);
    REQUIRE(broken.ready);
    scene.bench.device.SetPacedPresent(true);
    REQUIRE(scene.DrawPaced(DrawMode::UiOnly) == ErrorCode::None);
    CHECK(scene.bench.device.PacedPresents().Size() == 1);

    REQUIRE(scene.bench.laneRenderer.ReloadShaders(scene.bench.device, broken.set));
    const uint64 presents = scene.bench.device.PresentCount();
    REQUIRE(scene.DrawPaced(DrawMode::UiOnly) == ErrorCode::None);
    REQUIRE(scene.DrawPaced(DrawMode::UiOnly) == ErrorCode::None);
    CHECK(scene.bench.device.PacedPresents().Size() == 1);
    CHECK(scene.bench.device.PresentCount() == presents + 2);

    REQUIRE(scene.bench.laneRenderer.ReloadShaders(scene.bench.device, scene.shaders.set));
    REQUIRE(scene.DrawPaced(DrawMode::UiOnly) == ErrorCode::None);
    CHECK(scene.bench.device.PacedPresents().Size() == 2);
}

// 내보내지 않은 Direct 프레임의 입력 시각은 다음 present에 남지 않는다.
TEST(UiRender_DroppedFrameForgetsItsInputTime) {
    HdrBench scene;
    HdrFrame shown;
    shown.mode = DrawMode::UiOnly;
    shown.inputTime = 40;
    REQUIRE(scene.DrawFrame(Move(shown), false) == ErrorCode::None);
    CHECK(scene.bench.device.PresentInputTime() == 40);

    HdrFrame dropped;
    dropped.mode = DrawMode::UiOnly;
    dropped.inputTime = 50;
    dropped.breakGraph = true;
    CHECK(scene.DrawFrame(Move(dropped), false) == ErrorCode::InvalidArgument);
    CHECK(scene.bench.device.PresentInputTime() == 0);
}

} // namespace ui_hdr_window_tests_file

} // namespace rocks::ui
