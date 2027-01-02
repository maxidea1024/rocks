#include "UiRenderTestBench.h"

#include <RenderGraph/GraphResourcePool.h>
#include <RenderGraph/RenderGraph.h>
#include <RenderGraph/RenderTargetPasses.h>
#include <TestSupport/Test.h>
#include <UiCore/DrawBatch.h>
#include <UiCore/PaintList.h>
#include <UiCore/PaintMesh.h>
#include <UiRender/LaneUiRenderer.h>

// 게임의 render target에 UI 묶음을 그리는 시험이다(Docs/Design/ScreenCanvas 7장): 대상을 지우지
// 않고 잇는 것, 파이프라인을 여러 프레임에 나눠 만드는 동안 아무것도 그리지 않는 것, 대상 자신을
// 읽는 묶음의 거절. 그린 픽셀은 Sandbox 화면이 본다.
namespace rocks::ui {

namespace {

// 한 프레임에 요청 하나를 그린다. 값은 렌더 lane이 적는다.
struct TargetBatchOutcome {
    ErrorCode added = ErrorCode::None;
    ErrorCode executed = ErrorCode::None;
    uint64 recorded = 0;
    // 그래프에 더한 pass 수다.
    uint32 passes = 0;
};

struct TargetBatchFrame {
    const render::RenderTargetPasses* passes = nullptr;
    render::GraphResourcePool* pool = nullptr;
    render::RenderHandle target;
    TargetBatchOutcome* outcome = nullptr;
};

} // namespace

} // namespace rocks::ui

ROCKS_LANE_TRANSFERABLE(rocks::ui::TargetBatchFrame);

namespace rocks::ui {

namespace {

constexpr uint32 TargetBatchWidth = 32;
constexpr uint32 TargetBatchHeight = 16;
constexpr uint64 TargetBatchNumber = 7;

void RenderTargetBatch(render::RenderFrameContext& context, TargetBatchFrame& frame) noexcept {
    render::RenderGraph graph(render::MakeRenderGraphDesc(context, *frame.pool));
    auto target = graph.ImportTexture(frame.target, "Target", render::GraphImportOptions{});
    if (!target) {
        frame.outcome->added = target.Error();
        return;
    }

    render::RenderTargetPassReport report;
    report.owner = frame.outcome;
    report.number = TargetBatchNumber;
    report.recorded = [](void* owner, uint64 number) noexcept {
        static_cast<TargetBatchOutcome*>(owner)->recorded += number;
    };
    report.failed = [](void* owner, uint64, ErrorCode error) noexcept {
        static_cast<TargetBatchOutcome*>(owner)->executed = error;
    };
    auto added = frame.passes->AddPasses({.graph = graph,
                                          .device = context.Device(),
                                          .lane = context,
                                          .target = target.Value(),
                                          .format = testing::SurfaceFormat,
                                          .width = TargetBatchWidth,
                                          .height = TargetBatchHeight,
                                          .report = report});
    frame.outcome->added = added ? ErrorCode::None : added.Error();
    frame.outcome->passes = graph.PassCount();
    if (auto executed = graph.Execute(); !executed) {
        frame.outcome->executed = executed.Error();
    }
}

// 그릴 대상 하나와 렌더러다.
struct TargetBatchBench {
    TargetBatchBench() noexcept
        : types(bench.allocator),
          shaders(bench.allocator, bench.device, types.registry, &testing::FillUiLayout),
          pool(bench.allocator, bench.device) {
        REQUIRE(types.ready && shaders.ready && bench.Start());
        REQUIRE(bench.laneRenderer.Open(bench.device, shaders.set, testing::SurfaceFormat));
        auto made = UniquePtr<LaneUiRenderer>::TryMake(bench.allocator, bench.allocator, bench.lane,
                                                       bench.laneRenderer);
        REQUIRE(made);
        renderer = Move(made.Value());
        auto created = renderer->CreateRenderTarget(TargetBatchWidth, TargetBatchHeight,
                                                    UiTextureSampling::Image);
        REQUIRE(created && bench.Settle());
        target = created.Value();
    }

    ~TargetBatchBench() noexcept {
        if (renderer) {
            renderer->ReleaseTexture(target);
            (void)bench.Settle();
            renderer.Reset();
        }

        pool.Clear();
        bench.laneRenderer.Close(bench.device);
        (void)bench.lane.Shutdown();
    }

    // list를 기록해 한 프레임에 그린다.
    TargetBatchOutcome Draw(const PaintList& list) noexcept {
        TargetBatchOutcome outcome;
        DrawBatch batch(bench.allocator);
        CHECK(batch.Build(list));
        auto ticket = bench.lane.BeginFrame();
        CHECK(ticket);
        if (!ticket) {
            return outcome;
        }

        auto passes = renderer->RecordTargetPasses(bench.lane.Arena(ticket.Value()), batch);
        CHECK(passes);
        if (!passes) {
            (void)bench.lane.AbandonFrame(Move(ticket.Value()));
            return outcome;
        }

        TargetBatchFrame frame{passes.Value(), &pool, renderer->HandleOf(target), &outcome};
        CHECK(bench.lane.SubmitFrame(Move(ticket.Value()), Move(frame), &RenderTargetBatch));
        CHECK(bench.Settle());
        return outcome;
    }

    testing::LaneBench bench;
    testing::UiShaderRegistry types;
    render::testing::RegistryShaderSet shaders;
    render::GraphResourcePool pool;
    UniquePtr<LaneUiRenderer> renderer;
    UiTextureId target{};
};

// 겹치지 않는 삼각형 하나를 blend로 그린다.
Result<void> AddBlendTriangle(PaintList& list, PaintBlend blend) noexcept {
    const float left = static_cast<float>(blend) * 5.0f;
    const PaintPoint points[] = {
        {.position = {left, 0}}, {.position = {left + 4.0f, 0}}, {.position = {left, 4.0f}}};
    return list.TryAddMesh(Geometry::Root({TargetBatchWidth, TargetBatchHeight}, {}), points,
                           {.blend = blend}, 0);
}

} // namespace

// 파이프라인은 프레임마다 정한 수만 만든다. 다 만들기 전에는 아무것도 그리지 않고 NotReady다. 그린
// 뒤에는 더 만들지 않는다.
TEST(UiRender_TargetBatchWaitsForItsPipelines) {
    constexpr uint64 PerCall = UiLaneRenderer::TargetPipelinesPerCall;
    static_assert(PaintBlendCount > PerCall && PaintBlendCount <= 2 * PerCall);
    TargetBatchBench bench;
    PaintList list(bench.bench.allocator);
    for (uint32 blend = 0; blend < PaintBlendCount; ++blend) {
        REQUIRE(AddBlendTriangle(list, static_cast<PaintBlend>(blend)));
    }

    const auto& device = bench.bench.device;
    const usize before = device.LivePipelines();
    const TargetBatchOutcome waiting = bench.Draw(list);
    CHECK(waiting.added == ErrorCode::NotReady);
    CHECK(waiting.recorded == 0 && waiting.passes == 0);
    CHECK(device.LivePipelines() == before + PerCall);

    const TargetBatchOutcome drawn = bench.Draw(list);
    CHECK(drawn.added == ErrorCode::None && drawn.executed == ErrorCode::None);
    CHECK(drawn.recorded == TargetBatchNumber);
    CHECK(device.LivePipelines() == before + PaintBlendCount);

    const TargetBatchOutcome again = bench.Draw(list);
    CHECK(again.recorded == TargetBatchNumber);
    CHECK(device.LivePipelines() == before + PaintBlendCount);
    CHECK(device.ValidationErrorCount() == 0);
}

// 있던 그림을 지우지 않고 대상의 형식으로 그린다.
TEST(UiRender_TargetBatchKeepsTheTarget) {
    TargetBatchBench bench;
    PaintList list(bench.bench.allocator);
    REQUIRE(list.TryAddBox({Geometry::Root({4, 4}, {}), {1, 0, 0, 1}, 0}));
    auto& device = bench.bench.device;
    const usize bound = device.BoundPipelineFormats().Size();
    device.KeepDrawInputs(true);
    CHECK(bench.Draw(list).recorded == TargetBatchNumber);
    device.KeepDrawInputs(false);
    REQUIRE(device.DrawInputs().Size() == 1);
    CHECK(!device.DrawInputs()[0].cleared);
    REQUIRE(device.BoundPipelineFormats().Size() == bound + 1);
    CHECK(device.BoundPipelineFormats()[bound] == testing::SurfaceFormat);
}

// 대상 자신을 읽으면 그리지 않는다. 다시 부르지 않을 오류다.
TEST(UiRender_TargetBatchRefusesItsOwnTarget) {
    TargetBatchBench bench;
    PaintList list(bench.bench.allocator);
    PaintBox box;
    box.geometry = Geometry::Root({4, 4}, {});
    box.resource = bench.target;
    REQUIRE(list.TryAddBox(box));
    const TargetBatchOutcome refused = bench.Draw(list);
    CHECK(refused.added == ErrorCode::InvalidArgument);
    CHECK(refused.recorded == 0 && refused.passes == 0);
}

} // namespace rocks::ui
