#include "GraphTestSupport.h"

#include <TestSupport/Test.h>

// RG3 병렬 기록 시험이다(Docs/Design/RenderBase 8절 "RG3 병렬 기록 설계"): worker에서 기록한
// 기록 목록을 소유 스레드가 선언 순서로 재생하면 장치 호출 열(자원 생성 제외)이 직렬 실행과 같다.
// 순서는 ParallelFor join과 재생 순서로만 정해진다(시간에 기대지 않는다).
using namespace rocks;
namespace render_graph_parallel_tests_file {

using namespace rocks::render;
using namespace rocks::render::testing;
using graphics::ResourceAccess;

namespace {

TraceScopeName RasterName("Parallel.Raster");
TraceScopeName ComputeName("Parallel.Compute");
TraceScopeName CopyName("Parallel.Copy");
TraceScopeName UnusedName("Parallel.Unused");
TraceScopeName GroupName("Parallel.Group");

// 시험 그래프의 Raster pass 수다(pass마다 그리는 정점 수가 달라 순서가 호출 열에 드러난다).
constexpr uint32 RasterPasses = 4;
// 시험에 쓰는 worker 수다.
constexpr uint32 Workers = 3;
// 버퍼 크기(byte)다.
constexpr uint64 BufferBytes = 64;

// 자원 생성은 병렬 기록이 앞당기므로 대조에서 뺀다.
bool IsCreation(RecordingDevice::Op op) noexcept {
    return op == RecordingDevice::Op::CreateTexture || op == RecordingDevice::Op::CreateBuffer ||
           op == RecordingDevice::Op::CreateTextureView;
}

// 가속 구조 빌드 셋이다. 구획 목록은 이 함수의 지역 값이라, 기록 목록이 복사하지 않으면 재생 때
// 다른 값이 된다.
void RecordStructureBuilds(graphics::CommandContext& commands) noexcept {
    graphics::RayTriangleGeometry geometry[3];
    for (uint32 index = 0; index < 3; ++index) {
        geometry[index].triangleCount = index + 1;
    }

    graphics::BottomLevelBuild builds[2];
    builds[0].geometry = Span<const graphics::RayTriangleGeometry>(geometry, 1);
    builds[1].geometry = Span<const graphics::RayTriangleGeometry>(geometry + 1, 2);
    builds[1].scratchOffset = graphics::AccelerationStructureAlignment;
    builds[1].update = true;
    (void)commands.BuildBottomLevels(builds);
    for (graphics::RayTriangleGeometry& item : geometry) {
        item.triangleCount = 0;
    }

    graphics::TopLevelBuild top;
    top.instanceCount = 7;
    (void)commands.BuildTopLevel(top);
}

// 사슬 그래프: Raster 0..3(앞 결과를 읽어 다음에 그림) → Compute(버퍼 UAV) → Copy(버퍼 복사) →
// 출력. culled pass 하나와 구간 하나를 둔다.
void BuildGraph(RenderGraph& graph) noexcept {
    GraphTexture previous;
    GraphScope group(graph, GroupName);
    for (uint32 index = 0; index < RasterPasses; ++index) {
        auto target = graph.CreateTexture(TargetDesc(), "Target");
        if (!target) {
            return;
        }

        GraphPassAccesses accesses(graph);
        if (!previous.IsNull()) {
            accesses.Texture(previous, ResourceAccess::SrvGraphics);
        }

        accesses.RenderTarget(target.Value());
        const GraphTexture read = previous;
        const bool last = index + 1 == RasterPasses;
        auto added = graph.AddPass(
            RasterName, GraphPassKind::Raster,
            last ? GraphPassFlags::HasSideEffects : GraphPassFlags::None, accesses,
            [read, index](GraphPassContext& pass) noexcept {
                pass.Commands().PushMarker(StringView("Inside"));
                // 단계별 slot 묶기와 샘플러 값(복사한 desc·지우기)도
                // 재생된다(RenderBase 9.13절).
                pass.Commands().SetTexture(graphics::ShaderStage::Pixel, index, pass.Texture(read));
                graphics::SamplerDesc point;
                point.filter = graphics::Filter::Point;
                (void)pass.Commands().SetSampler(graphics::ShaderStage::Pixel, index,
                                                 (index & 1u) != 0 ? &point : nullptr);
                pass.Commands().Draw(3 + index);
                // 그린 뒤 텍스처 slot 비우기도 재생된다(9.13절 2항, 개정 79).
                pass.Commands().ClearTexture(graphics::ShaderStage::Pixel, index);
                pass.Commands().PopMarker();
            });
        (void)added;
        previous = target.Value();
    }

    graphics::BufferDesc bufferDesc;
    bufferDesc.size = BufferBytes;
    bufferDesc.usage = graphics::BufferUsage::ShaderRead | graphics::BufferUsage::ShaderWrite |
                       graphics::BufferUsage::Raw;
    auto source = graph.CreateBuffer(bufferDesc, "Source");
    auto destination = graph.CreateBuffer(bufferDesc, "Destination");
    if (!source || !destination) {
        return;
    }

    GraphPassAccesses compute(graph);
    compute.Buffer(source.Value(), ResourceAccess::UavCompute);
    (void)graph.AddPass(ComputeName, GraphPassKind::Compute, GraphPassFlags::None, compute,
                        [](GraphPassContext& pass) noexcept {
                            pass.Commands().Dispatch(2, 1, 1);
                            RecordStructureBuilds(pass.Commands());
                        });
    GraphPassAccesses copy(graph);
    copy.Buffer(source.Value(), ResourceAccess::CopySource)
        .Buffer(destination.Value(), ResourceAccess::CopyDestination);
    const GraphBuffer from = source.Value();
    const GraphBuffer to = destination.Value();
    (void)graph.AddPass(CopyName, GraphPassKind::Copy, GraphPassFlags::HasSideEffects, copy,
                        [from, to](GraphPassContext& pass) noexcept {
                            // 기록 장치는 버퍼 복사를 지원하지 않으므로 handle만 확인하고 marker를
                            // 남긴다.
                            pass.Commands().PushMarker(
                                pass.Buffer(to).IsNull() || pass.Buffer(from).IsNull() ? "Missing"
                                                                                       : "Copy");
                            pass.Commands().PopMarker();
                        });
    // 아무도 읽지 않아 제거된다(기록하지 않는다).
    auto unused = graph.CreateTexture(TargetDesc(), "Unused");
    if (unused) {
        GraphPassAccesses accesses(graph);
        accesses.RenderTarget(unused.Value());
        (void)graph.AddPass(UnusedName, GraphPassKind::Raster, GraphPassFlags::None, accesses,
                            [](GraphPassContext& pass) noexcept { pass.Commands().Draw(99); });
    }
}

struct RunResult {
    uint32 parallelPasses = 0;
    uint32 validationErrors = 0;
    bool executed = false;
};

RunResult Run(GraphBench& bench, GpuTrace& trace, WorkerScheduler* scheduler) noexcept {
    RunResult result;
    RenderGraphDesc desc = bench.Next(GraphMode::Deferred, &trace);
    desc.scheduler = scheduler;
    desc.scratch = &bench.allocator;
    RenderGraph graph(desc);
    BuildGraph(graph);
    result.executed = graph.Execute().IsOk();
    result.parallelPasses = graph.Stats().parallelPasses;
    result.validationErrors = graph.Stats().validationErrors;
    return result;
}

} // namespace

// 병렬 기록과 직렬 실행의 장치 호출 열(자원 생성 제외)과 전이 기록이 같다.
TEST(RenderGraph_ParallelRecordingMatchesSerialCalls) {
    GpuTraceSettings settings;
    settings.markers = true;
    GraphBench serial;
    GpuTrace serialTrace(serial.allocator, settings);
    const RunResult serialRun = Run(serial, serialTrace, nullptr);
    REQUIRE(serialRun.executed);
    CHECK(serialRun.parallelPasses == 0);

    GraphBench parallel;
    GpuTrace parallelTrace(parallel.allocator, settings);
    WorkerScheduler scheduler(parallel.allocator);
    WorkerSchedulerConfig config;
    config.workerCount = Workers;
    REQUIRE(scheduler.Start(config));
    const RunResult parallelRun = Run(parallel, parallelTrace, &scheduler);
    REQUIRE(scheduler.Shutdown());
    REQUIRE(parallelRun.executed);
    // Raster 4 + Compute + Copy를 기록했다(culled pass는 기록하지 않는다).
    CHECK(parallelRun.parallelPasses == RasterPasses + 2);
    CHECK(parallelRun.validationErrors == 0);

    Span<const RecordingDevice::Call> left = serial.device.Calls();
    Span<const RecordingDevice::Call> right = parallel.device.Calls();
    usize leftIndex = 0;
    usize rightIndex = 0;
    bool same = true;
    usize compared = 0;
    while (same) {
        while (leftIndex < left.Size() && IsCreation(left[leftIndex].op)) {
            ++leftIndex;
        }

        while (rightIndex < right.Size() && IsCreation(right[rightIndex].op)) {
            ++rightIndex;
        }

        if (leftIndex == left.Size() || rightIndex == right.Size()) {
            same = leftIndex == left.Size() && rightIndex == right.Size();
            break;
        }

        same = left[leftIndex] == right[rightIndex];
        ++leftIndex;
        ++rightIndex;
        ++compared;
    }

    CHECK(same);
    CHECK(compared > RasterPasses * 4);
    // 기록 목록이 ClearTexture를 pass마다 (단계, slot) 그대로 재생했다.
    usize clears = 0;
    for (const RecordingDevice::Call& call : right) {
        clears += call.op == RecordingDevice::Op::ClearTexture ? 1u : 0u;
    }

    CHECK(clears == RasterPasses);
    // 가속 구조 빌드도 구획 목록까지 그대로 재생했다.
    const Span<const RecordingDevice::StructureBuild> builds = parallel.device.StructureBuilds();
    REQUIRE(builds.Size() == 3 && serial.device.StructureBuilds().Size() == 3);
    CHECK(builds[0].geometryCount == 1 && builds[0].triangleCount == 1 && !builds[0].update);
    CHECK(builds[1].geometryCount == 2 && builds[1].triangleCount == 5 && builds[1].update);
    CHECK(builds[1].scratchOffset == graphics::AccelerationStructureAlignment);
    CHECK(builds[2].topLevel && builds[2].instanceCount == 7);
    for (usize index = 0; index < builds.Size(); ++index) {
        CHECK(builds[index] == serial.device.StructureBuilds()[index]);
    }

    CHECK(serial.device.TransitionLog().Size() == parallel.device.TransitionLog().Size());
    bool transitionsSame =
        serial.device.TransitionLog().Size() == parallel.device.TransitionLog().Size();
    for (usize index = 0; transitionsSame && index < serial.device.TransitionLog().Size();
         ++index) {
        const auto& a = serial.device.TransitionLog()[index];
        const auto& b = parallel.device.TransitionLog()[index];
        transitionsSame = a.texture == b.texture && a.range == b.range && a.before == b.before &&
                          a.after == b.after && a.phase == b.phase;
    }

    CHECK(transitionsSame);
    CHECK(serial.device.ValidationErrorCount() == 0);
    CHECK(parallel.device.ValidationErrorCount() == 0);
}

// 기록 목록에서 쓸 수 없는 호출(WriteTimestamp)은 그래프 실행 오류이고, 재생 때 실패한 호출
// (파이프라인 없는 SetDrawConstants)도 그 pass의 실행 오류다.
TEST(RenderGraph_ParallelRecordingReportsRecordAndReplayFailures) {
    GraphBench bench;
    WorkerScheduler scheduler(bench.allocator);
    WorkerSchedulerConfig config;
    config.workerCount = Workers;
    REQUIRE(scheduler.Start(config));
    const auto runWith = [&](bool timestamp) noexcept {
        RenderGraphDesc desc = bench.Next();
        desc.scheduler = &scheduler;
        desc.scratch = &bench.allocator;
        RenderGraph graph(desc);
        for (uint32 index = 0; index < 2; ++index) {
            auto target = graph.CreateTexture(TargetDesc(), "Target");
            if (!target) {
                return ErrorCode::OutOfMemory;
            }

            GraphPassAccesses accesses(graph);
            accesses.RenderTarget(target.Value());
            (void)graph.AddPass(RasterName, GraphPassKind::Raster, GraphPassFlags::HasSideEffects,
                                accesses, [timestamp](GraphPassContext& pass) noexcept {
                                    if (timestamp) {
                                        (void)pass.Commands().WriteTimestamp();
                                    } else {
                                        const uint8 bytes[16] = {};
                                        (void)pass.Commands().SetDrawConstants(
                                            Span<const uint8>(bytes, sizeof(bytes)));
                                    }
                                });
        }

        const ErrorCode error = graph.Execute().Error();
        if (error == ErrorCode::Unsupported) {
            return ContainsText(graph.LastError(), "parallel pass recording failed")
                       ? error
                       : ErrorCode::None;
        }

        return ContainsText(graph.LastError(), "failed on replay") ? error : ErrorCode::None;
    };
    CHECK(runWith(true) == ErrorCode::Unsupported);
    CHECK(runWith(false) == ErrorCode::InvalidArgument);
    REQUIRE(scheduler.Shutdown());
}

// NeverParallel pass는 기록 목록이 아니라 장치 기록에 직접 기록한다(Docs/Design/Renderer 50.7절
// UP3a1): 기록 목록에서 쓸 수 없는 WriteTimestamp도 되고, 나머지 pass만 병렬로 센다.
TEST(RenderGraph_NeverParallelPassRecordsDirectly) {
    GraphBench bench;
    WorkerScheduler scheduler(bench.allocator);
    WorkerSchedulerConfig config;
    config.workerCount = Workers;
    REQUIRE(scheduler.Start(config));
    {
        RenderGraphDesc desc = bench.Next();
        desc.scheduler = &scheduler;
        desc.scratch = &bench.allocator;
        RenderGraph graph(desc);
        uint64 stamped = 0;
        for (uint32 index = 0; index < 3; ++index) {
            auto target = graph.CreateTexture(TargetDesc(), "Target");
            REQUIRE(target);
            GraphPassAccesses accesses(graph);
            accesses.RenderTarget(target.Value());
            const bool direct = index == 1;
            const GraphPassFlags flags =
                direct ? GraphPassFlags::HasSideEffects | GraphPassFlags::NeverParallel
                       : GraphPassFlags::HasSideEffects;
            (void)graph.AddPass(RasterName, GraphPassKind::Raster, flags, accesses,
                                [direct, &stamped](GraphPassContext& pass) noexcept {
                                    if (direct && pass.Commands().WriteTimestamp()) {
                                        ++stamped;
                                    }

                                    // native 접근이 없는 장치는 기본 구현이 Unsupported다.
                                    if (direct && pass.Commands().BeginNativeCommands().Error() ==
                                                      ErrorCode::Unsupported) {
                                        ++stamped;
                                    }

                                    pass.Commands().Draw(3);
                                });
        }

        REQUIRE(graph.Execute());
        CHECK(stamped == 2);
        CHECK(graph.Stats().parallelPasses == 2);
    }

    REQUIRE(scheduler.Shutdown());
}

// pass 안에서 그리기 일부를 따로 재는 장부는 graphics 기록에 바로 쓰는 pass에만 준다. 명령을 모아
// 두는 병렬 기록과 계측이 없는 그래프에서는 null이다.
TEST(RenderGraph_PassContextGivesTheTraceOnlyToDirectRecording) {
    GraphBench bench;
    GpuTrace trace(bench.allocator);
    WorkerScheduler scheduler(bench.allocator);
    WorkerSchedulerConfig config;
    config.workerCount = Workers;
    REQUIRE(scheduler.Start(config));
    for (uint32 traced = 0; traced < 2; ++traced) {
        RenderGraphDesc desc = bench.Next(GraphMode::Deferred, traced != 0 ? &trace : nullptr);
        desc.scheduler = &scheduler;
        desc.scratch = &bench.allocator;
        RenderGraph graph(desc);
        // 시작 값은 null도 trace도 아니어야 pass가 실제로 적었는지 안다.
        GpuTrace untouched(bench.allocator);
        GpuTrace* given[3] = {&untouched, &untouched, &untouched};
        for (uint32 index = 0; index < 3; ++index) {
            auto target = graph.CreateTexture(TargetDesc(), "Target");
            REQUIRE(target);
            GraphPassAccesses accesses(graph);
            accesses.RenderTarget(target.Value());
            const GraphPassFlags flags =
                index == 1 ? GraphPassFlags::HasSideEffects | GraphPassFlags::NeverParallel
                           : GraphPassFlags::HasSideEffects;
            GpuTrace** const out = &given[index];
            REQUIRE(graph.AddPass(RasterName, GraphPassKind::Raster, flags, accesses,
                                  [out](GraphPassContext& pass) noexcept {
                                      *out = pass.Trace();
                                      pass.Commands().Draw(3);
                                  }));
        }

        REQUIRE(graph.Execute());
        CHECK(graph.Stats().parallelPasses == 2);
        CHECK(given[0] == nullptr);
        CHECK(given[1] == (traced != 0 ? &trace : nullptr));
        CHECK(given[2] == nullptr);
    }

    REQUIRE(scheduler.Shutdown());
}

// scheduler가 없거나 parallelRecording이 꺼져 있으면 직렬이다.
TEST(RenderGraph_ParallelRecordingNeedsASchedulerAndTheSwitch) {
    GraphBench bench;
    GpuTraceSettings settings;
    GpuTrace trace(bench.allocator, settings);
    WorkerScheduler scheduler(bench.allocator);
    REQUIRE(scheduler.Start({}));
    {
        RenderGraphDesc desc = bench.Next(GraphMode::Deferred, &trace);
        desc.scheduler = &scheduler;
        desc.scratch = &bench.allocator;
        desc.parallelRecording = false;
        RenderGraph graph(desc);
        BuildGraph(graph);
        REQUIRE(graph.Execute());
        CHECK(graph.Stats().parallelPasses == 0);
    }

    {
        RenderGraphDesc desc = bench.Next(GraphMode::Immediate, &trace);
        desc.scheduler = &scheduler;
        desc.scratch = &bench.allocator;
        RenderGraph graph(desc);
        BuildGraph(graph);
        REQUIRE(graph.Execute());
        CHECK(graph.Stats().parallelPasses == 0);
    }

    REQUIRE(scheduler.Shutdown());
}
} // namespace render_graph_parallel_tests_file
