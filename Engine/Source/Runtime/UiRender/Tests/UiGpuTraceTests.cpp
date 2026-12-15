#include "UiRenderTestBench.h"

#include <Core/Memory/SystemAllocator.h>
#include <RenderBase/GpuTrace.h>
#include <TestSupport/Test.h>
#include <TraceAnalysis/TraceModel.h>
#include <TraceCapture/Tests/TraceCaptureTestSupport.h>
#include <TraceCapture/TraceSession.h>
#include <UiCore/PaintList.h>
#include <UiRender/LaneUiRenderer.h>

// UI 렌더러 GPU 계측 시험이다(Docs/Design/UiToolkit 50.2절 "GPU 측정" — UB2). 장부를 넣으면 UI
// 그래프가 lane 프레임 번호로 GPU 프레임·pass 구간을 기록하고, 넣지 않으면 아무것도 기록하지
// 않는다. 그래프의 장치 제출·스왑 체인 획득 CPU 구간(GraphSubmit·GraphAcquire)도 본다. 기록
// 장치는 GPU 완료를 바로 알리고, 통지는 lane marker로만 기다린다(시간 무관).

namespace rocks::ui {

namespace {

using tracetest::MemoryOutput;

constexpr uint32 GpuTestWidth = 32;
constexpr uint32 GpuTestHeight = 16;
constexpr uint32 GpuTestFrames = 2;

TraceSessionSettings GpuTestSessionSettings(Allocator& allocator) noexcept {
    TraceSessionSettings settings;
    settings.allocator = &allocator;
    settings.writerMode = TraceWriterMode::Manual;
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

struct GpuTestRun {
    uint64 lastFrame = 0;
    uint64 recordings = 0;
    render::GpuTraceStats stats;
};

// 창 하나에 상자 하나를 GpuTestFrames번 그리고, 남은 통지를 장부에 넘긴 뒤 trace를 model로 읽는다.
// trace가 null이면 장부 없이 그린다.
bool RunGpuTestFrames(Allocator& allocator, render::GpuTrace* trace, TraceModel& model,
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
    bench.laneRenderer.SetGpuTrace(trace);
    if (!types.ready || !shaders.ready || !bench.Start()) {
        return false;
    }

    // 렌더러를 닫고 lane을 멈춘 뒤에 셰이더 집합이 부서진다(lease — 아래 끝에서).
    bool ok =
        static_cast<bool>(bench.laneRenderer.Open(bench.device, shaders.set, testing::BgraWindow));
    if (ok) {
        LaneUiRenderer renderer(bench.allocator, bench.lane, bench.laneRenderer);
        // 기록 장치는 OS 창을 보지 않는다(null이 아니기만 하면 된다).
        int fakeNativeWindow = 0;
        UiWindowSurfaceDesc windowDesc;
        windowDesc.nativeWindow = &fakeNativeWindow;
        windowDesc.width = GpuTestWidth;
        windowDesc.height = GpuTestHeight;
        auto surface = renderer.CreateWindowSurface(windowDesc);
        PaintList content(bench.allocator);
        DrawBatch batch(bench.allocator);
        ok = surface && bench.Settle() &&
             content.TryAddBox({Geometry::Root({8, 4}, {}), {1, 1, 1, 1}, 0}) &&
             batch.Build(content);
        for (uint32 frame = 0; ok && frame < GpuTestFrames; ++frame) {
            UiDrawBuffer buffer(bench.allocator);
            ok = buffer.AddWindow(surface.Value(), GpuTestWidth, GpuTestHeight, {0, 0, 0, 1},
                                  batch) &&
                 renderer.DrawWindows(buffer);
        }

        // 실행기와 같은 순서다: lane 비우기 → GPU 완료 → inbox의 완료 처리(timestamp 통지).
        ok = ok && bench.Settle() && bench.lane.WaitFramesIdle() && bench.Settle();
        Array<render::RenderNotice> notices(bench.allocator);
        ok = ok && bench.lane.Notices().TakeAll(notices);
        if (trace) {
            trace->Consume(notices.View());
            run.stats = trace->Stats();
        }

        run.lastFrame = renderer.LastFrameNumber();
        run.recordings = bench.laneRenderer.Statistics().recordings;
        if (surface) {
            ok = renderer.DestroyWindowSurface(surface.Value()) && ok;
        }

        ok = ok && bench.Settle();
    }

    bench.laneRenderer.Close(bench.device);
    ok = bench.lane.Shutdown() && ok;
    bench.laneRenderer.SetGpuTrace(nullptr);
    ok = ok && session.Pump();
    session.Stop();
    return ok && model.Build(output.bytes.View());
}

} // namespace

TEST(UiRender_LaneRendererRecordsGpuScopesWithATrace) {
    SystemAllocator allocator;
    render::GpuTraceSettings settings;
    settings.markers = false;
    settings.timestamps = true;
    render::GpuTrace trace(allocator, settings);
    TraceModel model(allocator);
    GpuTestRun run;
    REQUIRE(RunGpuTestFrames(allocator, &trace, model, run));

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
        bool framed = false;
        for (const TraceModelGpuFrame& record : model.GpuFrames()) {
            framed = framed || record.frame == frame;
        }

        CHECK(framed);
        // 그 프레임에 UI pass(이름이 Ui로 시작)의 깊이 0 GPU 구간이 있다.
        bool passed = false;
        for (const TraceModelGpuScope& scope : model.GpuScopes()) {
            passed =
                passed ||
                (scope.frame == frame && scope.depth == 0 &&
                 model.ScopeName(scope.nameId).StartsWith("Ui", StringComparison::CaseSensitive));
        }

        CHECK(passed);
    }

    // 창 pass마다 스왑 체인 획득과 제출(present)이 CPU 구간으로 남는다.
    CHECK(CountCpuScopes(model, "GraphAcquire") >= GpuTestFrames);
    CHECK(CountCpuScopes(model, "GraphSubmit") >= GpuTestFrames);
    CHECK(CountCpuScopes(model, "UiLaneRender") == GpuTestFrames);
}

TEST(UiRender_LaneRendererRecordsNoGpuScopesWithoutATrace) {
    SystemAllocator allocator;
    TraceModel model(allocator);
    GpuTestRun run;
    REQUIRE(RunGpuTestFrames(allocator, nullptr, model, run));

    CHECK(run.lastFrame == GpuTestFrames);
    CHECK(model.GpuFrames().IsEmpty());
    CHECK(model.GpuScopes().IsEmpty());
    CHECK(CountCpuScopes(model, "UiLaneRender") == GpuTestFrames);
}

} // namespace rocks::ui
