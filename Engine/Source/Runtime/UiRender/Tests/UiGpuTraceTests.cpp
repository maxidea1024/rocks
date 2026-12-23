#include "UiRenderTestBench.h"

#include <Core/Memory/SystemAllocator.h>
#include <RenderBase/GpuTrace.h>
#include <RenderBase/RenderLane.h>
#include <TestSupport/Test.h>
#include <TraceAnalysis/TraceModel.h>
#include <TraceCapture/Tests/TraceCaptureTestSupport.h>
#include <TraceCapture/TraceSession.h>
#include <UiCore/PaintList.h>
#include <UiRender/LaneUiRenderer.h>

// UI 렌더러 GPU 계측 시험이다(Docs/Design/UiToolkit 50.2절 "GPU 측정" — UB2). 장부를 넣으면 UI
// 그래프가 lane 프레임 번호로 GPU 프레임·pass 구간을 기록하고(대상이 둘이면 같은 번호로 기록 둘),
// 넣지 않으면 아무것도 기록하지 않는다. 그래프의 장치 제출·스왑 체인 획득 CPU 구간(GraphSubmit·
// GraphAcquire)도 본다. Thread lane에서는 GPU 완료를 기록 장치 gate(HoldCompletions·CompleteAll)로
// 늦춰, 예산 실행기의 완료 대기 순서(WaitFramesIdle → marker → 통지)가 통지를 모두 내는지 본다.
// 시간 무관.

namespace rocks::ui {

namespace {

using tracetest::MemoryOutput;

constexpr uint32 GpuTestWidth = 32;
constexpr uint32 GpuTestHeight = 16;
constexpr uint32 GpuTestFrames = 2;
constexpr uint32 GpuTestMaxWindows = 2;

// Thread lane 시험은 GPU 완료를 붙잡은 채 모든 프레임을 그린다. 프레임 수가 slot 수를 넘으면
// BeginFrame이 빈 slot을 끝없이 기다린다.
static_assert(GpuTestFrames <= render::MinFrameSlots);

TraceSessionSettings GpuTestSessionSettings(Allocator& allocator) noexcept {
    TraceSessionSettings settings;
    settings.allocator = &allocator;
    settings.writerMode = TraceWriterMode::Manual;
    return settings;
}

render::GpuTraceSettings GpuTestTraceSettings() noexcept {
    render::GpuTraceSettings settings;
    settings.markers = false;
    settings.timestamps = true;
    return settings;
}

uint32 CountCpuScopes(const TraceModel& model, StringView name) noexcept {
    uint32 count = 0;
    for (const TraceModelThread& thread : model.Threads()) {
        for (const TraceModelScope& scope : thread.scopes) {
            count += scope.ended && model.ScopeName(scope.nameId) == name ? 1 : 0;
        }
    }

    return count;
}

uint32 CountGpuFrameRecords(const TraceModel& model, uint64 frame) noexcept {
    uint32 count = 0;
    for (const TraceModelGpuFrame& record : model.GpuFrames()) {
        count += record.frame == frame ? 1 : 0;
    }

    return count;
}

// 그 프레임에 UI pass(이름이 Ui로 시작)의 깊이 0 GPU 구간이 있는지다.
bool HasUiPassScope(const TraceModel& model, uint64 frame) noexcept {
    for (const TraceModelGpuScope& scope : model.GpuScopes()) {
        if (scope.frame == frame && scope.depth == 0 &&
            model.ScopeName(scope.nameId).StartsWith("Ui", StringComparison::CaseSensitive)) {
            return true;
        }
    }

    return false;
}

struct GpuTestOptions {
    // null이면 장부 없이 그린다.
    render::GpuTrace* trace = nullptr;
    // 한 lane 프레임에 그리는 창(대상) 수다(1..GpuTestMaxWindows).
    uint32 windows = 1;
    // 참이면 Thread lane에서 GPU 완료를 gate로 늦춘다.
    bool threadLane = false;
};

struct GpuTestRun {
    uint64 lastFrame = 0;
    uint64 recordings = 0;
    // Thread lane에서 GPU 완료 전(gate를 열기 전) 통지를 넘긴 뒤의 장부 수다.
    render::GpuTraceStats held;
    render::GpuTraceStats stats;
};

bool ConsumeGpuTestNotices(testing::LaneBench& bench, render::GpuTrace* trace) noexcept {
    Array<render::RenderNotice> notices(bench.allocator);
    if (!bench.lane.Notices().TakeAll(notices)) {
        return false;
    }

    if (trace) {
        trace->Consume(notices.View());
    }

    return true;
}

bool StartGpuTestLane(testing::LaneBench& bench, bool threadLane) noexcept {
    if (!threadLane) {
        return bench.Start();
    }

    render::RenderLaneConfig config;
    config.mode = render::RenderLaneMode::Thread;
    config.frameSlots = render::MinFrameSlots;
    config.hangTimeoutMs = 0;
    return static_cast<bool>(bench.lane.Start(config));
}

// 창 options.windows개에 상자 하나씩을 GpuTestFrames번 그리고, 예산 실행기와 같은 순서로 GPU
// 완료를 기다려 통지를 장부에 넘긴 뒤 trace를 model로 읽는다.
bool RunGpuTestFrames(Allocator& allocator, const GpuTestOptions& options, TraceModel& model,
                      GpuTestRun& run) noexcept {
    MemoryOutput output(allocator);
    TraceSession session;
    if (!session.Start(GpuTestSessionSettings(allocator)) ||
        !render::RegisterGpuTraceTypes(session) ||
        !session.AttachCallbackOutput(&MemoryOutput::Write, &output) ||
        !session.SetChannelEnabled(render::GpuTraceChannel, true) ||
        !session.SetChannelEnabled(TraceCpuChannel, true)) {
        return false;
    }

    testing::LaneBench bench;
    testing::UiShaderRegistry types(bench.allocator);
    render::testing::RegistryShaderSet shaders(bench.allocator, bench.device, types.registry,
                                               &testing::FillUiLayout);
    bench.laneRenderer.SetGpuTrace(options.trace);
    if (!types.ready || !shaders.ready || options.windows == 0 ||
        options.windows > GpuTestMaxWindows) {
        return false;
    }

    // 장치는 lane 시작 전과 종료 뒤에만 이 스레드 것이다(Thread lane) — 렌더러는 그때 열고 닫는다.
    // 셰이더 집합은 렌더러를 닫은 뒤에 부서진다(lease — 아래 끝에서).
    if (!bench.laneRenderer.Open(bench.device, shaders.set, testing::LinearWindow)) {
        return false;
    }

    bool ok = StartGpuTestLane(bench, options.threadLane);
    if (ok) {
        LaneUiRenderer renderer(bench.allocator, bench.lane, bench.laneRenderer);
        // 기록 장치는 OS 창을 보지 않는다(null이 아니기만 하면 된다).
        int fakeNativeWindows[GpuTestMaxWindows]{};
        UiWindowSurfaceId surfaces[GpuTestMaxWindows]{};
        uint32 created = 0;
        for (; ok && created < options.windows; ++created) {
            UiWindowSurfaceDesc windowDesc;
            windowDesc.nativeWindow = &fakeNativeWindows[created];
            windowDesc.width = GpuTestWidth;
            windowDesc.height = GpuTestHeight;
            auto surface = renderer.CreateWindowSurface(windowDesc);
            ok = static_cast<bool>(surface);
            if (ok) {
                surfaces[created] = surface.Value();
            }
        }

        PaintList content(bench.allocator);
        DrawBatch batch(bench.allocator);
        ok = ok && bench.Settle() &&
             content.TryAddBox({Geometry::Root({8, 4}, {}), {1, 1, 1, 1}, 0}) &&
             batch.Build(content);
        if (options.threadLane) {
            bench.device.HoldCompletions(true);
        }

        for (uint32 frame = 0; ok && frame < GpuTestFrames; ++frame) {
            UiDrawBuffer buffer(bench.allocator);
            for (uint32 window = 0; ok && window < options.windows; ++window) {
                ok = static_cast<bool>(buffer.AddWindow(surfaces[window], GpuTestWidth,
                                                        GpuTestHeight, {0, 0, 0, 1}, batch));
            }

            ok = ok && renderer.DrawWindows(buffer);
        }

        if (options.threadLane) {
            // GPU 완료 전에는 lane을 비워도 GPU 구간이 나오지 않는다.
            ok = ok && bench.Settle() && ConsumeGpuTestNotices(bench, options.trace);
            if (options.trace) {
                run.held = options.trace->Stats();
            }

            bench.device.HoldCompletions(false);
            bench.device.CompleteAll();
        }

        // 예산 실행기와 같은 순서다. Thread lane은 lane을 이미 비웠으므로 GPU 완료 → marker
        // 하나(inbox의 완료 처리 — timestamp 통지)만으로 장부가 비어야 한다.
        if (options.threadLane) {
            ok = ok && bench.lane.WaitFramesIdle() && bench.Settle();
        } else {
            ok = ok && bench.Settle() && bench.lane.WaitFramesIdle() && bench.Settle();
        }

        ok = ok && ConsumeGpuTestNotices(bench, options.trace);
        if (options.trace) {
            run.stats = options.trace->Stats();
        }

        run.lastFrame = renderer.LastFrameNumber();
        run.recordings = bench.laneRenderer.Statistics().recordings;
        for (uint32 window = 0; window < created; ++window) {
            ok = renderer.DestroyWindowSurface(surfaces[window]) && ok;
        }

        ok = ok && bench.Settle();
    }

    ok = bench.lane.Shutdown() && ok;
    bench.laneRenderer.Close(bench.device);
    bench.laneRenderer.SetGpuTrace(nullptr);
    ok = ok && session.Pump();
    session.Stop();
    return ok && model.Build(output.bytes.View());
}

} // namespace

TEST(UiRender_LaneRendererRecordsGpuScopesWithATrace) {
    SystemAllocator allocator;
    render::GpuTrace trace(allocator, GpuTestTraceSettings());
    TraceModel model(allocator);
    GpuTestRun run;
    REQUIRE(RunGpuTestFrames(allocator, {.trace = &trace}, model, run));

    // lane 프레임 번호는 1부터다. 장부는 같은 번호로 GPU 프레임을 남긴다.
    CHECK(run.lastFrame == GpuTestFrames);
    CHECK(run.stats.timing);
    CHECK(run.stats.pending == 0);
    CHECK(run.stats.invalid == 0);
    CHECK(run.stats.framesRecorded == GpuTestFrames);
    // 창 그래프 하나가 프레임마다 장치 기록을 하나 이상 연다.
    CHECK(run.recordings >= GpuTestFrames);

    CHECK(model.GpuFrames().Size() == GpuTestFrames);
    for (uint64 frame = 1; frame <= GpuTestFrames; ++frame) {
        CHECK(CountGpuFrameRecords(model, frame) == 1);
        CHECK(HasUiPassScope(model, frame));
    }

    // 창 pass마다 스왑 체인 획득과 제출(present)이 CPU 구간으로 남는다.
    CHECK(CountCpuScopes(model, "GraphAcquire") >= GpuTestFrames);
    CHECK(CountCpuScopes(model, "GraphSubmit") >= GpuTestFrames);
    CHECK(CountCpuScopes(model, "UiLaneRender") == GpuTestFrames);
}

// 한 lane 프레임의 대상 둘(창 둘)은 그래프 둘이고, 같은 프레임 번호로 GPU 프레임 기록 둘을 낸다
// (집계가 그 번호로 합친다 — UiBudgetAnalysis ReadBudgetGpuFrames).
TEST(UiRender_LaneRendererRecordsOneGpuFramePerTargetWithTheLaneFrameNumber) {
    SystemAllocator allocator;
    render::GpuTrace trace(allocator, GpuTestTraceSettings());
    TraceModel model(allocator);
    GpuTestRun run;
    REQUIRE(
        RunGpuTestFrames(allocator, {.trace = &trace, .windows = GpuTestMaxWindows}, model, run));

    CHECK(run.lastFrame == GpuTestFrames);
    CHECK(run.stats.pending == 0);
    CHECK(run.stats.invalid == 0);
    CHECK(run.stats.framesRecorded == GpuTestFrames * GpuTestMaxWindows);
    CHECK(model.GpuFrames().Size() == GpuTestFrames * GpuTestMaxWindows);
    for (uint64 frame = 1; frame <= GpuTestFrames; ++frame) {
        CHECK(CountGpuFrameRecords(model, frame) == GpuTestMaxWindows);
        CHECK(HasUiPassScope(model, frame));
    }

    CHECK(CountCpuScopes(model, "UiLaneRender") == GpuTestFrames);
    CHECK(CountCpuScopes(model, "GraphSubmit") >= GpuTestFrames * GpuTestMaxWindows);
}

// Thread lane: GPU 완료 전에는 구간이 모두 pending이고, 완료 뒤 WaitFramesIdle → marker 한 번이면
// timestamp 통지가 모두 나와 pending이 0이 된다(예산 실행기의 FinishBudgetGpu 순서).
TEST(UiRender_LaneRendererGpuScopesResolveAfterIdleAndOneMarkerOnAThreadLane) {
    SystemAllocator allocator;
    render::GpuTrace trace(allocator, GpuTestTraceSettings());
    TraceModel model(allocator);
    GpuTestRun run;
    REQUIRE(RunGpuTestFrames(allocator, {.trace = &trace, .threadLane = true}, model, run));

    CHECK(run.held.framesRecorded == 0);
    CHECK(run.held.scopesRecorded == 0);
    CHECK(run.held.pending != 0);
    CHECK(run.stats.pending == 0);
    CHECK(run.stats.invalid == 0);
    CHECK(run.stats.framesRecorded == GpuTestFrames);
    CHECK(model.GpuFrames().Size() == GpuTestFrames);
    for (uint64 frame = 1; frame <= GpuTestFrames; ++frame) {
        CHECK(CountGpuFrameRecords(model, frame) == 1);
    }
}

TEST(UiRender_LaneRendererRecordsNoGpuScopesWithoutATrace) {
    SystemAllocator allocator;
    TraceModel model(allocator);
    GpuTestRun run;
    REQUIRE(RunGpuTestFrames(allocator, {}, model, run));

    CHECK(run.lastFrame == GpuTestFrames);
    CHECK(model.GpuFrames().IsEmpty());
    CHECK(model.GpuScopes().IsEmpty());
    CHECK(CountCpuScopes(model, "UiLaneRender") == GpuTestFrames);
}

} // namespace rocks::ui
