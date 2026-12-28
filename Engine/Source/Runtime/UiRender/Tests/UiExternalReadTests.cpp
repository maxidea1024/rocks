#include "UiRenderTestBench.h"

#include <Core/Memory/FrameArena.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Move.h>
#include <RenderGraph/GraphPassAccesses.h>
#include <RenderGraph/GraphResourcePool.h>
#include <RenderGraph/RenderGraph.h>
#include <TestSupport/Test.h>
#include <UiCore/DrawBatch.h>
#include <UiCore/PaintList.h>
#include <UiRender/LaneUiRenderer.h>

// UI가 같은 그래프의 앞 pass가 쓴 바깥 텍스처(장면이 그린 render target)를 읽는 시험이다
// (Docs/Design/RenderTargetTexture 6.1절). 기록 장치로 상태 전이를 본다.

namespace rocks::ui {

namespace ui_external_read_tests_file {

namespace {

constexpr uint32 WindowWidth = 32;
constexpr uint32 WindowHeight = 16;
constexpr uint32 TargetSide = 8;

TraceScopeName WriteTargetName("UiExternalRead.Write");

struct ExternalReadFrame {
    UiLaneRenderer* renderer = nullptr;
    render::GraphResourcePool* pool = nullptr;
    UiFrameTarget target;
    // 앞 pass가 쓰는 텍스처다. 비었으면 앞 pass가 없다.
    render::RenderHandle written{};
    ErrorCode* result = nullptr;
    // 쓴 텍스처를 읽기로 바꾸는 전이의 수다.
    uint32* readTransitions = nullptr;
};

} // namespace

} // namespace ui_external_read_tests_file

} // namespace rocks::ui

ROCKS_LANE_TRANSFERABLE(rocks::ui::ui_external_read_tests_file::ExternalReadFrame);

namespace rocks::ui {

namespace ui_external_read_tests_file {

namespace {

Result<void> AddWriter(render::RenderGraph& graph, render::RenderHandle handle) noexcept {
    render::GraphImportOptions options;
    options.finalAccess = graphics::ResourceAccess::SrvGraphics;
    auto target = graph.ImportTexture(handle, "UiExternalReadTarget", options);
    if (!target) {
        return Result<void>::Failure(target.Error());
    }

    render::GraphPassAccesses accesses(graph);
    accesses.RenderTarget(target.Value(), render::GraphLoadAction::Clear, {0, 1, 0, 1});
    auto added =
        graph.AddPass(WriteTargetName, render::GraphPassKind::Raster, render::GraphPassFlags::None,
                      accesses, [](render::GraphPassContext&) noexcept {});
    return added ? Result<void>::Success() : Result<void>::Failure(added.Error());
}

void RenderExternalRead(render::RenderFrameContext& context, ExternalReadFrame& frame) noexcept {
    render::RenderGraph graph(render::MakeRenderGraphDesc(context, *frame.pool));
    Result<void> done = Result<void>::Success();
    if (!frame.written.IsNull()) {
        done = AddWriter(graph, frame.written);
    }

    if (done) {
        done = frame.renderer->AddPasses(graph, context, frame.target);
    }

    if (done) {
        done = graph.Execute();
    }

    // 쓰는 pass가 0번이다. 그 뒤 pass 앞의 전이만 센다(그래프 끝의 전이는 늦다).
    for (const render::GraphTransitionRecord& record : graph.Transitions()) {
        if (record.pass > 0 && record.pass < graph.Stats().passes &&
            record.before == graphics::ResourceAccess::RenderTarget &&
            record.after == graphics::ResourceAccess::SrvGraphics) {
            ++*frame.readTransitions;
        }
    }

    *frame.result = done ? ErrorCode::None : done.Error();
}

// 바깥 텍스처 하나를 상자로 그리는 창이다.
struct ExternalReadBench {
    ExternalReadBench() noexcept
        : types(bench.allocator),
          shaders(bench.allocator, bench.device, types.registry, &testing::FillUiLayout),
          pool(bench.allocator, bench.device), batch(bench.allocator) {
        REQUIRE(types.ready && shaders.ready && bench.Start());
        REQUIRE(bench.laneRenderer.Open(bench.device, shaders.set, testing::SurfaceFormat));
        auto made = UniquePtr<LaneUiRenderer>::TryMake(bench.allocator, bench.allocator, bench.lane,
                                                       bench.laneRenderer);
        REQUIRE(made);
        renderer = Move(made.Value());
        UiWindowSurfaceDesc desc;
        desc.nativeWindow = &fakeNativeWindow;
        desc.width = WindowWidth;
        desc.height = WindowHeight;
        auto surface = renderer->CreateWindowSurface(desc);
        auto target =
            renderer->CreateRenderTarget(TargetSide, TargetSide, UiTextureSampling::Image);
        REQUIRE(surface && target && bench.Settle());
        window = surface.Value();
        owned = target.Value();
        handle = renderer->HandleOf(owned);
        auto registered = renderer->RegisterExternalTexture(handle, TargetSide, TargetSide);
        REQUIRE(registered);
        external = registered.Value();

        PaintList list(bench.allocator);
        Brush brush;
        brush.mode = BrushMode::Image;
        brush.resource = external;
        REQUIRE(list.TryAddBrush(Geometry::Root({8, 8}, {}), brush, {1, 1, 1, 1}, 0));
        REQUIRE(batch.Build(list));
    }

    ~ExternalReadBench() noexcept {
        renderer->ReleaseTexture(external);
        renderer->ReleaseTexture(owned);
        CHECK(renderer->DestroyWindowSurface(window));
        CHECK(bench.Settle());
        renderer.Reset();
        pool.Clear();
        bench.laneRenderer.Close(bench.device);
        CHECK(bench.lane.Shutdown());
    }

    // isOwnTarget이면 창 대신 그 텍스처에 그린다(자기 내용을 읽는 그림이다).
    ErrorCode Draw(bool isWritten, bool isOwnTarget = false) noexcept {
        ErrorCode result = ErrorCode::NotReady;
        readTransitions = 0;
        const usize commands = batch.Commands().Size();
        Array<UiFrameTexture> textures(bench.allocator);
        if (!textures.TryResize(commands)) {
            return ErrorCode::OutOfMemory;
        }

        for (UiFrameTexture& texture : textures) {
            texture = {handle, UiTextureSampling::Image, false, true};
        }

        auto ticket = bench.lane.BeginFrame();
        if (!ticket) {
            return ticket.Error();
        }

        ExternalReadFrame frame;
        frame.renderer = &bench.laneRenderer;
        frame.pool = &pool;
        frame.target.width = isOwnTarget ? TargetSide : WindowWidth;
        frame.target.height = isOwnTarget ? TargetSide : WindowHeight;
        if (isOwnTarget) {
            frame.target.renderTarget = handle;
        } else {
            frame.target.window = window;
        }

        frame.target.batch.vertices = batch.Vertices();
        frame.target.batch.indices = batch.Indices();
        frame.target.batch.commands = batch.Commands();
        frame.target.batch.textures = textures.View();
        frame.written = isWritten ? handle : render::RenderHandle{};
        frame.result = &result;
        frame.readTransitions = &readTransitions;
        if (auto submitted =
                bench.lane.SubmitFrame(Move(ticket.Value()), Move(frame), &RenderExternalRead);
            !submitted) {
            return submitted.Error();
        }

        return bench.Settle() ? result : ErrorCode::NotReady;
    }

    testing::LaneBench bench;
    testing::UiShaderRegistry types;
    render::testing::RegistryShaderSet shaders;
    render::GraphResourcePool pool;
    DrawBatch batch;
    UniquePtr<LaneUiRenderer> renderer;
    int fakeNativeWindow = 0;
    UiWindowSurfaceId window{};
    UiTextureId owned{};
    UiTextureId external{};
    render::RenderHandle handle{};
    uint32 readTransitions = 0;
};

} // namespace

// 앞 pass가 쓴 텍스처는 UI pass 앞에서 읽기로 바뀐다. 이 그래프에 없는 텍스처는 선언하지 않는다.
TEST(UiRender_DeclaresReadsOfTexturesWrittenInTheSameGraph) {
    ExternalReadBench scene;
    REQUIRE(scene.Draw(true) == ErrorCode::None);
    CHECK(scene.readTransitions == 1);
    CHECK(scene.bench.device.ValidationErrorCount() == 0);

    REQUIRE(scene.Draw(false) == ErrorCode::None);
    CHECK(scene.readTransitions == 0);
    CHECK(scene.bench.device.ValidationErrorCount() == 0);
}

// 자기가 그리는 대상은 읽기로 선언하지 않는다. 선언하면 한 pass가 같은 텍스처를 읽고 써서 그래프가
// 프레임 전체를 거절한다.
TEST(UiRender_OwnTargetIsNotDeclaredAsRead) {
    ExternalReadBench scene;
    CHECK(scene.Draw(true, true) == ErrorCode::None);
    CHECK(scene.readTransitions == 0);
}

// 프레임에 복사한 텍스처는 바깥 것인지를 담는다.
TEST(UiRender_FrameTexturesTellExternalOnes) {
    ExternalReadBench scene;
    auto target = scene.renderer->CreateRenderTarget(16, 8, UiTextureSampling::Image);
    REQUIRE(target);
    UiDrawBuffer buffer(scene.bench.allocator);
    REQUIRE(buffer.AddOffscreen(target.Value(), 16, 8, {0, 0, 0, 1}, scene.batch));
    FrameArena arena(scene.bench.allocator);
    auto packet = scene.renderer->RecordWindows(arena, buffer);
    REQUIRE(packet);
    REQUIRE(packet.Value().Targets().Size() == 1);
    const UiFrameBatch& copied = packet.Value().Targets()[0].batch;
    REQUIRE(copied.textures.Size() == 1);
    CHECK(copied.textures[0].handle == scene.handle && copied.textures[0].external);
    scene.renderer->ReleaseTexture(target.Value());
}

} // namespace ui_external_read_tests_file

} // namespace rocks::ui
