#include "BudgetRunner.h"

#include "../DemoLog.h"
#include "BudgetCountingAllocator.h"
#include "BudgetReport.h"
#include "EditorBudgetScene.h"
#include "EditorWidgetBudgetScene.h"
#include "GameBudgetScene.h"
#include "GameWidgetBudgetScene.h"
#include "GameWidgetCacheBudgetScene.h"
#include "VirtualListBudgetScene.h"
#include "VirtualListWidgetBudgetScene.h"

#include <Base/NumericLimits.h>
#include <Core/Diagnostics/Log.h>
#include <Core/FileRead.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/ScopeExit.h>
#include <Graphics/DeviceTypes.h>
#include <Localization/Loc.h>
#include <Platform/Clock.h>
#include <Platform/File.h>
#include <PlatformWindow/Window.h>
#include <RenderBase/GpuTrace.h>
#include <RenderBase/RenderLane.h>
#include <TraceAnalysis/TraceModel.h>
#include <TraceCapture/TraceCpuScope.h>
#include <TraceCapture/TraceSession.h>
#include <UiBudgetAnalysis/BudgetCpuLoad.h>
#include <UiBudgetAnalysis/BudgetCpuLoadWatch.h>
#include <UiBudgetAnalysis/BudgetGpuFrames.h>
#include <UiBudgetAnalysis/BudgetLaneFrames.h>
#include <UiCore/PaintList.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Layout/Frame.h>
#include <UiFramework/Lists/ListView.h>
#include <UiRender/LaneUiRenderer.h>
#include <UiRender/UiLaneRenderer.h>
#include <UiRender/VectorImageAtlas.h>
#include <UiWindowHost/Text/FontText.h>
#include <UiWindowHost/Text/FontTextShaper.h>
#include <UiWindowHost/Window/FrameSamples.h>
#include <UiWindowHost/Window/UiWindow.h>
#include <UiWindowHost/Window/UiWindowSet.h>

namespace rocks::ui::budget {

namespace {

constexpr StringView BudgetDirectory = "Saved/UiDemo/Budget";
constexpr TextLiteral BudgetWindowTitle = Invariant("Rocks UI Budget");
constexpr float BudgetRequiredScale = 1.0f;
constexpr double BudgetMillisecondsPerNanosecond = 1.0e-6;
// trace 파일 읽기 상한이다(600프레임 × 경우 9의 CPU 구간은 수십 MB 아래다).
constexpr uint64 BudgetTraceFileLimit = 1024ull * 1024 * 1024;
// 데움의 최소 길이(ns)다(50.6절 UB3c — 측정 전 부하 확인 창). vsync가 꺼져 빠른 장면의 120프레임은
// 0.1–0.3 s다.
constexpr uint64 BudgetWarmupMinimumNanoseconds =
    uint64{BudgetWarmupMinimumMilliseconds} * 1'000'000;
// 측정 프레임을 감싸는 게임 lane 구간이다(BudgetMeasureScope와 같은 이름).
TraceScopeName BudgetMeasureName("UiBudgetMeasure");

// 장면 이름과 결과 파일이다. trace 경로는 AttachFileOutput이 NUL 끝 문자열을 받아 따로 둔다.
struct BudgetSceneEntry {
    StringView name;
    const char* tracePath;
    StringView reportFile;
};

constexpr BudgetSceneEntry BudgetScenes[] = {
    {"Game", "Saved/UiDemo/Budget/Game.rtrace", "Game.json"},
    {"Editor", "Saved/UiDemo/Budget/Editor.rtrace", "Editor.json"},
    {"VirtualList", "Saved/UiDemo/Budget/VirtualList.rtrace", "VirtualList.json"},
    {"GameWidget", "Saved/UiDemo/Budget/GameWidget.rtrace", "GameWidget.json"},
    {"EditorWidget", "Saved/UiDemo/Budget/EditorWidget.rtrace", "EditorWidget.json"},
    {"VirtualListWidget", "Saved/UiDemo/Budget/VirtualListWidget.rtrace", "VirtualListWidget.json"},
    {"GameWidgetCache", "Saved/UiDemo/Budget/GameWidgetCache.rtrace", "GameWidgetCache.json"},
};

enum class BudgetSceneId : uint8 {
    Game,
    Editor,
    VirtualList,
    GameWidget,
    EditorWidget,
    VirtualListWidget,
    GameWidgetCache
};

const BudgetSceneEntry* FindBudgetScene(StringView name, BudgetSceneId& id) noexcept {
    uint8 index = 0;
    for (const BudgetSceneEntry& entry : BudgetScenes) {
        if (entry.name == name) {
            id = static_cast<BudgetSceneId>(index);
            return &entry;
        }

        ++index;
    }

    return nullptr;
}

Result<UniquePtr<BudgetScene>> MakeBudgetScene(Allocator& allocator, BudgetSceneId id) noexcept {
    switch (id) {
    case BudgetSceneId::Game: {
        auto made = UniquePtr<GameBudgetScene>::TryMake(allocator, allocator);
        return made ? Result<UniquePtr<BudgetScene>>::Success(Move(made.Value()))
                    : Result<UniquePtr<BudgetScene>>::Failure(made.Error());
    }
    case BudgetSceneId::Editor: {
        auto made = UniquePtr<EditorBudgetScene>::TryMake(allocator, allocator);
        return made ? Result<UniquePtr<BudgetScene>>::Success(Move(made.Value()))
                    : Result<UniquePtr<BudgetScene>>::Failure(made.Error());
    }
    case BudgetSceneId::VirtualList: {
        auto made = UniquePtr<VirtualListBudgetScene>::TryMake(allocator);
        return made ? Result<UniquePtr<BudgetScene>>::Success(Move(made.Value()))
                    : Result<UniquePtr<BudgetScene>>::Failure(made.Error());
    }
    case BudgetSceneId::GameWidget: {
        auto made = UniquePtr<GameWidgetBudgetScene>::TryMake(allocator, allocator);
        return made ? Result<UniquePtr<BudgetScene>>::Success(Move(made.Value()))
                    : Result<UniquePtr<BudgetScene>>::Failure(made.Error());
    }
    case BudgetSceneId::EditorWidget: {
        auto made = UniquePtr<EditorWidgetBudgetScene>::TryMake(allocator, allocator);
        return made ? Result<UniquePtr<BudgetScene>>::Success(Move(made.Value()))
                    : Result<UniquePtr<BudgetScene>>::Failure(made.Error());
    }
    case BudgetSceneId::VirtualListWidget: {
        auto made = UniquePtr<VirtualListWidgetBudgetScene>::TryMake(allocator);
        return made ? Result<UniquePtr<BudgetScene>>::Success(Move(made.Value()))
                    : Result<UniquePtr<BudgetScene>>::Failure(made.Error());
    }
    case BudgetSceneId::GameWidgetCache: {
        auto made = UniquePtr<GameWidgetCacheBudgetScene>::TryMake(allocator, allocator);
        return made ? Result<UniquePtr<BudgetScene>>::Success(Move(made.Value()))
                    : Result<UniquePtr<BudgetScene>>::Failure(made.Error());
    }
    }

    return Result<UniquePtr<BudgetScene>>::Failure(ErrorCode::InvalidArgument);
}

// 화면 잠금 중이면 창 present가 막혀 시간이 늘어난다(측정하지 않는다). 잠금 상태를 모르는
// 플랫폼은 경고를 남기고 진행한다(UT3 판정은 Win64 — 50.4절).
bool BudgetSessionUnlocked(StringView when) noexcept {
    auto locked = platform::QueryDesktopSessionLocked();
    if (!locked) {
        if (locked.Error() == ErrorCode::Unsupported) {
            Log::Warning(LogUiDemo,
                         "The desktop lock state is not known on this platform {When}; the budget "
                         "assumes an unlocked session",
                         when);
            return true;
        }

        Log::Error(LogUiDemo, "The desktop lock state could not be read {When} ({Error})", when,
                   ErrorCodeName(locked.Error()));
        return false;
    }

    if (locked.Value()) {
        Log::Error(LogUiDemo,
                   "The desktop session is locked {When}; window presents are blocked, so the "
                   "budget is not measured",
                   when);
        return false;
    }

    return true;
}

// lane에 지금까지 게시한 작업(UI 프레임 포함)이 끝날 때까지 기다린다(시간으로 기다리지 않는다).
Result<void> DrainBudgetLane(render::RenderLane& lane) noexcept {
    auto marker = lane.PostMarker();
    if (!marker) {
        return Result<void>::Failure(marker.Error());
    }

    return lane.WaitMarker(marker.Value());
}

// 실행 하나가 경우마다 쓰는 것이다.
struct BudgetRun {
    const BudgetRunDesc& desc;
    BudgetScene& scene;
    UiWindowSet& windows;
    UiWindow& window;
    Frame& host;
    FrameSamples& samples;
    BudgetCountingAllocator& counted;
    SharedPtr<TextShaper> shaper;
    // 프레임마다 가져가는 lane 통지, 측정 프레임의 장면 갱신 시간(ms)과 게임 lane UI CPU(ms)다.
    Array<render::RenderNotice>& notices;
    Array<double>& modelTimes;
    Array<double>& gameTimes;
    // 다른 프로세스 부하 표본(이 플랫폼에서 읽지 못하면 시작하지 않는다)과, 읽지 못한다는 경고를
    // 실행에 한 번 남겼는지다.
    BudgetCpuLoadWatch cpu{};
    bool cpuUnsupportedReported = false;
};

// 다른 프로세스 부하 표본을 새로 시작한다(50.6절 UB3c). 이 플랫폼에서 읽지 못하면 경고를 실행에 한
// 번 남기고 진행한다(잠금 확인과 같다 — UT3 판정은 Win64). OS 조회 실패는 Error다.
Result<void> StartBudgetCpuWatch(BudgetRun& run) noexcept {
    platform::CpuTimes times;
    const platform::CpuTimesQuery query = platform::QueryCpuTimes(times);
    if (query == platform::CpuTimesQuery::Unsupported) {
        if (!run.cpuUnsupportedReported) {
            run.cpuUnsupportedReported = true;
            Log::Warning(LogUiDemo,
                         "The machine CPU times are not known on this platform or machine (more "
                         "than one processor group); the budget does not check the load of "
                         "other processes");
        }

        return Result<void>::Success();
    }

    if (query != platform::CpuTimesQuery::Ok) {
        Log::Error(LogUiDemo, "The machine CPU times could not be read before the budget frames");
        return Result<void>::Failure(ErrorCode::DependencyFailed);
    }

    run.cpu.Start(times, platform::MonotonicNanoseconds());
    return Result<void>::Success();
}

// 시작한 표본이면 OS CPU 시간을 읽는다(실패는 Error). when은 로그의 영어 구절이다.
Result<platform::CpuTimes> ReadBudgetCpuTimes(StringView when) noexcept {
    platform::CpuTimes times;
    if (platform::QueryCpuTimes(times) != platform::CpuTimesQuery::Ok) {
        Log::Error(LogUiDemo, "The machine CPU times could not be read {When}", when);
        return Result<platform::CpuTimes>::Failure(ErrorCode::DependencyFailed);
    }

    return Result<platform::CpuTimes>::Success(times);
}

// 표본 간격이 지났으면 지난 표본부터의 부하를 읽는다(프레임 경계에서 — sleep 없음, 규칙은
// BudgetCpuLoadWatch).
Result<void> SampleBudgetCpuWatch(BudgetRun& run) noexcept {
    const uint64 now = platform::MonotonicNanoseconds();
    if (!run.cpu.Due(now)) {
        return Result<void>::Success();
    }

    auto times = ReadBudgetCpuTimes("during the budget frames");
    if (!times) {
        return Result<void>::Failure(times.Error());
    }

    run.cpu.Sample(times.Value(), now);
    return Result<void>::Success();
}

// 표본을 끝내 평균·구간 최댓값을 내고 한도를 넘으면 그 경우를 거절한다(Busy와 Error — 50.6절
// UB3c). record면 값을 결과에 적는다(측정 프레임). phase는 로그의 영어 낱말(warm-up·measured)이다.
Result<void> FinishBudgetCpuWatch(BudgetRun& run, BudgetCaseResult& result, StringView phase,
                                  bool record) noexcept {
    if (!run.cpu.Started()) {
        return Result<void>::Success();
    }

    const uint64 now = platform::MonotonicNanoseconds();
    auto times = ReadBudgetCpuTimes("after the budget frames");
    if (!times) {
        return Result<void>::Failure(times.Error());
    }

    const BudgetCpuLoadSummary summary = run.cpu.Finish(times.Value(), now);
    if (record) {
        result.cpuLoadKnown = true;
        result.otherCpuLoad = summary.average;
        result.otherCpuLoadPeak = summary.peak;
        result.otherCpuLoadIntervals = summary.intervals;
        result.otherCpuLoadWindowMilliseconds =
            static_cast<double>(summary.windowNanoseconds) * BudgetMillisecondsPerNanosecond;
    }

    if (BudgetCpuLoadExceedsLimit(summary)) {
        Log::Error(LogUiDemo,
                   "Other processes used {Load:.3f} of the machine CPU time during the {Phase} "
                   "frames of the budget case {Case} (peak {Peak:.3f} over {Intervals} full "
                   "intervals in {Window:.0f} ms, limit {Limit:.2f}); pause the other builds and "
                   "tests and measure again",
                   summary.average, phase, result.name, summary.peak, summary.intervals,
                   static_cast<double>(summary.windowNanoseconds) * BudgetMillisecondsPerNanosecond,
                   BudgetOtherCpuLoadLimit);
        return Result<void>::Failure(ErrorCode::Busy);
    }

    return Result<void>::Success();
}

// lane 통지를 모두 가져가 GPU 장부에 넘긴다(timestamp 통지가 GPU 구간이 된다). 이 실행기가 유일한
// 소비자다.
Result<void> ConsumeBudgetNotices(BudgetRun& run) noexcept {
    run.notices.Clear();
    if (auto taken = run.desc.lane.Notices().TakeAll(run.notices); !taken) {
        return taken;
    }

    run.desc.gpu.Consume(run.notices.View());
    return Result<void>::Success();
}

// 측정 프레임의 GPU 완료를 기다려 timestamp 통지를 모두 장부에 넘긴다(50.2절 "완료 통지" —
// 시간으로 기다리지 않는다). slot은 fence 통지 때 비지만 timestamp 통지는 lane이 inbox의 완료를
// 처리할 때 나오므로 marker를 한 번 더 기다린다(marker 작업이 inbox를 먼저 처리한다). phase는
// 실패 로그에 어느 프레임 묶음(데움·측정) 뒤였는지 남기는 영어 낱말이다.
Result<void> FinishBudgetGpu(BudgetRun& run, const BudgetCaseResult& result,
                             StringView phase) noexcept {
    if (auto idle = run.desc.lane.WaitFramesIdle(); !idle) {
        return idle;
    }

    if (auto drained = DrainBudgetLane(run.desc.lane); !drained) {
        return drained;
    }

    if (auto consumed = ConsumeBudgetNotices(run); !consumed) {
        return consumed;
    }

    const uint64 pending = run.desc.gpu.Stats().pending;
    if (pending != 0) {
        Log::Error(LogUiDemo,
                   "The budget case {Case} still waits for {Pending} GPU timestamp scopes after "
                   "the {Phase} frames went idle",
                   result.name, pending, phase);
        return Result<void>::Failure(ErrorCode::DependencyFailed);
    }

    return Result<void>::Success();
}

// 장면 갱신과 창 프레임을 count번 돈다. measured가 있으면 측정 프레임이다: 장면 갱신 시간을
// modelTimes에 쌓고(미리 잡은 칸 — 측정 중 할당 없음, 50.2절 "모델 갱신") UI 통계를 measured에
// 더한다.
Result<void> StepBudgetFrames(BudgetRun& run, uint64 first, uint32 count,
                              BudgetUiStatistics* measured) noexcept {
    for (uint64 frame = first; frame < first + count; ++frame) {
        const uint64 updateStart = platform::MonotonicNanoseconds();
        if (auto updated = run.scene.Update(frame); !updated) {
            Log::Error(LogUiDemo, "The budget scene update failed at frame {Frame} ({Error})",
                       frame, ErrorCodeName(updated.Error()));
            return updated;
        }

        if (measured) {
            const double milliseconds =
                static_cast<double>(platform::MonotonicNanoseconds() - updateStart) *
                BudgetMillisecondsPerNanosecond;
            if (auto added = run.modelTimes.TryPushBack(milliseconds); !added) {
                return added;
            }
        }

        if (auto stepped = run.windows.Step(); !stepped) {
            Log::Error(LogUiDemo, "The budget window frame failed at frame {Frame} ({Error})",
                       frame, ErrorCodeName(stepped.Error()));
            return Result<void>::Failure(stepped.Error());
        }

        if (measured) {
            measured->Add(run.window.Statistics());
        }

        if (auto consumed = ConsumeBudgetNotices(run); !consumed) {
            return consumed;
        }

        if (auto sampled = SampleBudgetCpuWatch(run); !sampled) {
            return sampled;
        }
    }

    return Result<void>::Success();
}

// 장면 갱신 없이 창 프레임 하나를 돈다(데움 연장 — 장면 상태와 장면 프레임 번호를 바꾸지 않아 측정
// 첫 프레임의 장면 상태가 시간에 따라 달라지지 않는다, 50.6절 UB3c).
Result<void> StepBudgetIdleFrame(BudgetRun& run) noexcept {
    if (auto stepped = run.windows.Step(); !stepped) {
        Log::Error(LogUiDemo,
                   "The budget window frame failed during the warm-up extension ({Error})",
                   ErrorCodeName(stepped.Error()));
        return Result<void>::Failure(stepped.Error());
    }

    if (auto consumed = ConsumeBudgetNotices(run); !consumed) {
        return consumed;
    }

    return SampleBudgetCpuWatch(run);
}

// 장면 부분 나무를 새 목록에 따로 기록해 자기 그리기를 낸 Element를 센다(창 목록은 paint cache가
// 다시 쓴 부분을 기록하지 않고 창 장식도 들어 있다 — 50.2절 "보이는 Element 수").
Result<usize> CountBudgetPaintingElements(BudgetRun& run, const Element& content) noexcept {
    Application& app = run.window.App();
    PaintList list(run.desc.allocator);
    list.SetTheme(&app.Theme());
    list.SetVectorImageResolver(&run.desc.icons);
    list.SetFrameTime(app.GetFrameTime());
    if (auto painted = content.Paint(list, 0); !painted) {
        return Result<usize>::Failure(painted.Error());
    }

    return Result<usize>::Success(list.PaintingElements());
}

bool CheckBudgetClientSize(BudgetRun& run) noexcept {
    const platform::Window& native = run.window.NativeWindow();
    if (native.Width() == BudgetWindowWidth && native.Height() == BudgetWindowHeight) {
        return true;
    }

    Log::Error(LogUiDemo,
               "The budget window client is {Width}x{Height}, expected {Expected}x{High}",
               native.Width(), native.Height(), BudgetWindowWidth, BudgetWindowHeight);
    return false;
}

Result<void> MeasureBudgetCase(BudgetRun& run, uint32 caseIndex,
                               BudgetCaseResult& result) noexcept {
    result.name = run.scene.CaseName(caseIndex);
    BudgetSceneContext context{run.counted, run.desc.font, run.shaper, &run.window.App()};
    auto content = run.scene.Build(context, caseIndex);
    if (!content) {
        Log::Error(LogUiDemo, "The budget case {Case} could not be built ({Error})", result.name,
                   ErrorCodeName(content.Error()));
        return Result<void>::Failure(content.Error());
    }

    if (auto added = run.host.TryAddChild(content.Value()); !added) {
        return added;
    }

    ROCKS_ON_SCOPE_EXIT {
        (void)run.host.RemoveChild(*content.Value());
    };
    // 데움 프레임 동안 다른 프로세스 부하가 한도를 넘으면 측정 전에 거절한다(50.6절 UB3c —
    // sleep으로 기다리지 않고 데움 프레임으로 잰다). 부하를 읽을 수 있으면 데움은 장면 120프레임 뒤
    // 1초가 될 때까지 장면 갱신 없는 빈 프레임을 더 돈다.
    const uint64 warmupStart = platform::MonotonicNanoseconds();
    if (auto started = StartBudgetCpuWatch(run); !started) {
        return started;
    }

    if (auto warmed = StepBudgetFrames(run, 0, BudgetWarmupFrames, nullptr); !warmed) {
        return warmed;
    }

    while (run.cpu.Started() &&
           platform::MonotonicNanoseconds() - warmupStart < BudgetWarmupMinimumNanoseconds) {
        if (auto idled = StepBudgetIdleFrame(run); !idled) {
            return idled;
        }

        ++result.warmupIdleFrames;
    }

    if (auto quiet = FinishBudgetCpuWatch(run, result, "warm-up", false); !quiet) {
        return quiet;
    }

    if (!CheckBudgetClientSize(run)) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    auto painting = CountBudgetPaintingElements(run, *content.Value());
    if (!painting) {
        Log::Error(LogUiDemo, "The budget case {Case} could not be recorded for counting ({Error})",
                   result.name, ErrorCodeName(painting.Error()));
        return Result<void>::Failure(painting.Error());
    }

    result.paintingElements = painting.Value();
    result.expectedPaintingElements = run.scene.ExpectedPaintingElements();
    // 데움 프레임의 GPU 완료까지 기다려 통지를 모두 넘긴다. 측정은 GPU가 빈 상태에서 시작하고,
    // 데움의 무효 구간이 이 경우의 기준값 뒤로 넘어오지 않는다(50.2절 "완료 통지").
    if (auto settled = FinishBudgetGpu(run, result, "warm-up"); !settled) {
        return settled;
    }

    // 데움 프레임이 장부를 거쳤으므로 GPU 시간을 잴 수 있는지 안다(채널·설정·장치 지원).
    if (!run.desc.gpu.Stats().timing) {
        Log::Error(LogUiDemo,
                   "--budget needs GPU timestamps and clock calibration; '{Adapter}' "
                   "does not provide them",
                   run.desc.device.adapterName);
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    // 데움 프레임이 쌓은 표본 행을 버린다(칸은 장면 시작 때 잡았다 — 측정 중 할당 없음).
    run.samples.Clear();
    run.modelTimes.Clear();
    run.gameTimes.Clear();
    if (auto reserved = run.modelTimes.TryReserve(run.desc.frames); !reserved) {
        return reserved;
    }

    if (auto reserved = run.gameTimes.TryReserve(run.desc.frames); !reserved) {
        return reserved;
    }

    // lane이 쉬는 동안 기준을 읽는다(UiLaneRenderer 수는 렌더 lane 값이다).
    const uint64 firstFrame = run.desc.renderer.LastFrameNumber() + 1;
    const uint64 recordingsBefore = run.desc.laneRenderer.Statistics().recordings;
    const uint64 invalidBefore = run.desc.gpu.Stats().invalid;
    ListView* view = run.scene.CountedView();
    if (view) {
        view->ResetStats();
    }

    if (auto started = StartBudgetCpuWatch(run); !started) {
        return started;
    }

    const uint64 allocationsBefore = run.counted.Allocations();
    {
        CpuScope measure(BudgetMeasureName);
        if (auto measured = StepBudgetFrames(run, BudgetWarmupFrames, run.desc.frames, &result.ui);
            !measured) {
            return measured;
        }

        // lane 구간이 측정 구간 안에서 끝나게 비운다.
        if (auto drained = DrainBudgetLane(run.desc.lane); !drained) {
            return drained;
        }
    }

    if (auto quiet = FinishBudgetCpuWatch(run, result, "measured", true); !quiet) {
        return quiet;
    }

    if (auto finished = FinishBudgetGpu(run, result, "measured"); !finished) {
        return finished;
    }

    result.frames = {firstFrame, run.desc.renderer.LastFrameNumber()};
    if (result.frames.last + 1 - result.frames.first != run.desc.frames) {
        Log::Error(LogUiDemo,
                   "The budget case {Case} submitted render lane frames {First}..{Last} for "
                   "{Frames} measured frames",
                   result.name, result.frames.first, result.frames.last, run.desc.frames);
        return Result<void>::Failure(ErrorCode::DependencyFailed);
    }

    result.recordingsPerFrame =
        static_cast<double>(run.desc.laneRenderer.Statistics().recordings - recordingsBefore) /
        static_cast<double>(run.desc.frames);
    result.timestampInvalid = run.desc.gpu.Stats().invalid - invalidBefore;
    if (result.timestampInvalid != 0) {
        Log::Error(
            LogUiDemo,
            "The budget case {Case} dropped {Invalid} GPU timestamp scopes ({Recordings:.2f} "
            "device recordings per frame); the device timestamp slots ran out",
            result.name, result.timestampInvalid, result.recordingsPerFrame);
        return Result<void>::Failure(ErrorCode::CapacityExceeded);
    }

    if (run.samples.Count() != run.desc.frames || run.modelTimes.Size() != run.desc.frames) {
        Log::Error(LogUiDemo,
                   "The budget case {Case} recorded {Count} frames and {Updates} model updates of "
                   "{Frames} frames",
                   result.name, run.samples.Count(), run.modelTimes.Size(), run.desc.frames);
        return Result<void>::Failure(ErrorCode::DependencyFailed);
    }

    for (usize index = 0; index < run.samples.Count(); ++index) {
        const uint32 drawn = run.samples.Row(index).drawnWindows;
        if (drawn != 1) {
            Log::Error(LogUiDemo,
                       "The budget case {Case} drew {Drawn} windows in measured frame {Frame} "
                       "(each frame must redraw the scene window once)",
                       result.name, drawn, index);
            return Result<void>::Failure(ErrorCode::DependencyFailed);
        }
    }

    for (usize stage = 0; stage < FrameStageCount; ++stage) {
        result.stages[stage] = run.samples.Stage(static_cast<FrameStage>(stage));
    }

    // 게임 lane UI CPU = 프레임마다 단계 합(SlotWait 제외) + 그 프레임의 장면 갱신이다(50.2절 "모델
    // 갱신"). ComputeFramePercentiles는 배열을 제자리에서 정렬하므로 프레임 짝을 맞춘 합을 먼저
    // 만들고 백분위는 그 뒤에 낸다.
    for (usize index = 0; index < run.modelTimes.Size(); ++index) {
        const double frame = run.modelTimes[index] + FrameSamples::UiCpuOf(run.samples.Row(index));
        if (auto added = run.gameTimes.TryPushBack(frame); !added) {
            return added;
        }
    }

    result.gameUi = ComputeFramePercentiles(run.gameTimes.View());
    result.modelUpdate = ComputeFramePercentiles(run.modelTimes.View());
    if (view) {
        result.counted = true;
        result.listStats = view->Stats();
        result.allocations = run.counted.Allocations() - allocationsBefore;
    }

    return Result<void>::Success();
}

// 경우의 GPU 값을 frames 범위로 읽는다(바쁜 시간·간격 백분위, pass별 p95).
Result<void> ReadBudgetGpuCase(const BudgetRunDesc& desc, const TraceModel& model, uint64 frequency,
                               BudgetCaseResult& result) noexcept {
    Array<BudgetGpuFrame> frames(desc.allocator);
    if (auto read = ReadBudgetGpuFrames(model.GpuScopes().View(), model.GpuFrames().View(),
                                        BudgetGpuQueueId, result.frames, frequency, frames);
        !read) {
        Log::Error(LogUiDemo,
                   "The GPU frames {First}..{Last} of budget case {Case} could not be read "
                   "({Error})",
                   result.frames.first, result.frames.last, result.name,
                   ErrorCodeName(read.Error()));
        return read;
    }

    Array<double> busy(desc.allocator);
    Array<double> span(desc.allocator);
    for (const BudgetGpuFrame& frame : frames) {
        if (!busy.TryPushBack(frame.busy) || !span.TryPushBack(frame.span)) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }
    }

    result.gpuBusy = ComputeFramePercentiles(busy.View());
    result.gpuSpan = ComputeFramePercentiles(span.View());
    Array<uint32> names(desc.allocator);
    if (auto listed = ListBudgetGpuPassNames(model.GpuScopes().View(), BudgetGpuQueueId,
                                             result.frames, names);
        !listed) {
        return listed;
    }

    if (names.Size() > BudgetMaxGpuPasses) {
        Log::Error(LogUiDemo,
                   "The budget case {Case} has {Count} GPU pass names; the report keeps at most "
                   "{Limit}",
                   result.name, names.Size(), BudgetMaxGpuPasses);
        return Result<void>::Failure(ErrorCode::CapacityExceeded);
    }

    result.gpuPassCount = names.Size();
    for (usize index = 0; index < names.Size(); ++index) {
        if (auto read = ReadBudgetGpuPassFrames(model.GpuScopes().View(), BudgetGpuQueueId,
                                                names[index], result.frames, frequency, busy);
            !read) {
            return read;
        }

        result.gpuPasses[index] = {model.ScopeName(names[index]),
                                   ComputeFramePercentiles(busy.View()).p95};
    }

    return Result<void>::Success();
}

// trace 파일을 model로 읽어 경우마다 렌더 lane·GPU 값을 채운다. 결과의 pass 이름은 model을
// 가리킨다(결과를 쓸 때까지 model이 산다).
Result<void> ReadBudgetTrace(const BudgetRunDesc& desc, const BudgetSceneEntry& entry,
                             TraceModel& model, Span<BudgetCaseResult> results) noexcept {
    Array<uint8> bytes(desc.allocator);
    bool existed = false;
    if (auto read = ReadWholeFile(platform::PhysicalFileSystem(), StringView(entry.tracePath),
                                  BudgetTraceFileLimit, bytes, existed);
        !read || !existed) {
        Log::Error(LogUiDemo, "The budget trace '{Path}' could not be read ({Error})",
                   StringView(entry.tracePath),
                   read ? StringView("missing") : StringView(ErrorCodeName(read.Error())));
        return Result<void>::Failure(read ? ErrorCode::NotFound : read.Error());
    }

    if (auto built = model.Build(bytes.View()); !built) {
        Log::Error(LogUiDemo, "The budget trace '{Path}' could not be analyzed ({Error})",
                   StringView(entry.tracePath), ErrorCodeName(built.Error()));
        return built;
    }

    const uint64 frequency = model.Decoder().Header().tickFrequency;
    const BudgetLaneScopeIds ids = FindBudgetLaneScopeIds(model);
    Array<BudgetLaneFrame> frames(desc.allocator);
    Array<double> ui(desc.allocator);
    Array<double> build(desc.allocator);
    Array<double> residual(desc.allocator);
    for (usize index = 0; index < results.Size(); ++index) {
        BudgetCaseResult& result = results[index];
        if (auto read = ReadBudgetLaneFrames(model.Threads().View(), ids,
                                             static_cast<uint32>(index), frequency, frames);
            !read) {
            Log::Error(LogUiDemo,
                       "The render lane scopes of budget case {Case} could not be read ({Error})",
                       result.name, ErrorCodeName(read.Error()));
            return read;
        }

        if (frames.Size() != desc.frames) {
            Log::Error(LogUiDemo,
                       "The budget case {Case} has {Count} render lane frames for {Frames} "
                       "measured frames",
                       result.name, frames.Size(), desc.frames);
            return Result<void>::Failure(ErrorCode::CorruptData);
        }

        ui.Clear();
        build.Clear();
        residual.Clear();
        for (const BudgetLaneFrame& frame : frames) {
            if (!ui.TryPushBack(frame.ui) || !build.TryPushBack(frame.build) ||
                !residual.TryPushBack(frame.residual)) {
                return Result<void>::Failure(ErrorCode::OutOfMemory);
            }
        }

        result.laneUi = ComputeFramePercentiles(ui.View());
        result.laneBuild = ComputeFramePercentiles(build.View());
        result.laneResidual = ComputeFramePercentiles(residual.View());
        if (auto gpu = ReadBudgetGpuCase(desc, model, frequency, result); !gpu) {
            return gpu;
        }
    }

    return Result<void>::Success();
}

// 실행 조건을 확인한다(50.2절 "실행 조건" — 어기면 재지 않는다).
bool CheckBudgetConditions(const BudgetRunDesc& desc) noexcept {
    if constexpr (!IsDevelopmentBuild) {
        Log::Error(LogUiDemo, "--budget needs a Development build; Debug and Release numbers are "
                              "not judged");
        return false;
    }

    if (desc.device.software) {
        Log::Error(LogUiDemo, "--budget needs a hardware adapter; '{Adapter}' is a software device",
                   desc.device.adapterName);
        return false;
    }

    return BudgetSessionUnlocked("before measuring");
}

Result<UniquePtr<platform::Window>> CreateBudgetWindow(Allocator& allocator) noexcept {
    platform::WindowDesc windowDesc;
    windowDesc.title = BudgetWindowTitle.Source();
    windowDesc.width = BudgetWindowWidth;
    windowDesc.height = BudgetWindowHeight;
    windowDesc.centerInWorkArea = true;
    // 제품 주 창처럼 테두리를 직접 그린다(제목 막대는 client 안 — UE 에디터 주 창도 같다). 바깥
    // 크기가 client와 같아 폭 1920 작업 영역에도 1920×1080 client가 들어간다(50.2절 "실행 조건").
    // 직접 그린 테두리를 지원하지 않는 플랫폼은 Create가 Unsupported로 실패하고 측정하지 않는다.
    windowDesc.frame = platform::WindowFrame::Custom;
    auto window = platform::Window::Create(allocator, windowDesc);
    if (!window) {
        Log::Error(LogUiDemo, "The budget window could not be created ({Error})",
                   ErrorCodeName(window.Error()));
        return window;
    }

    const float scale = window.Value()->DpiScale();
    if (scale != BudgetRequiredScale) {
        Log::Error(LogUiDemo,
                   "The budget window monitor scale is {Scale}; --budget needs scale 1 (move the "
                   "window to a 100% monitor)",
                   scale);
        return Result<UniquePtr<platform::Window>>::Failure(ErrorCode::Unsupported);
    }

    auto area = window.Value()->WorkAreaAt({0, 0});
    if (!area) {
        Log::Error(LogUiDemo, "The budget window work area could not be read ({Error})",
                   ErrorCodeName(area.Error()));
        return Result<UniquePtr<platform::Window>>::Failure(area.Error());
    }

    const int32 width = area.Value().max.x - area.Value().min.x;
    const int32 height = area.Value().max.y - area.Value().min.y;
    if (width < static_cast<int32>(BudgetWindowWidth) ||
        height < static_cast<int32>(BudgetWindowHeight)) {
        Log::Error(LogUiDemo, "The work area is {Width}x{Height}; --budget needs {Need}x{High}",
                   width, height, BudgetWindowWidth, BudgetWindowHeight);
        return Result<UniquePtr<platform::Window>>::Failure(ErrorCode::Unsupported);
    }

    return window;
}

// 장면의 모든 경우를 잰다. trace 세션은 경우 앞뒤로 열려 있다. counted는 장면이 짓는 데 쓰는
// allocator다(장면보다 오래 산다 — 장면은 이 함수가 끝난 뒤 그 메모리를 돌려준다).
Result<void> MeasureBudgetScene(const BudgetRunDesc& desc, BudgetScene& scene,
                                BudgetCountingAllocator& counted,
                                Array<BudgetCaseResult>& results) noexcept {
    auto window = CreateBudgetWindow(desc.allocator);
    if (!window) {
        return Result<void>::Failure(window.Error());
    }

    auto host = SharedPtr<Frame>::TryMake(desc.allocator, desc.allocator);
    auto shaper = SharedPtr<FontTextShaper>::TryMake(desc.allocator, desc.allocator, desc.font);
    if (!host || !shaper) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    // host는 칠하지 않는다 — 창 바탕(테마 Background, 창 clear 색)이 장면 틈에 보이게 한다. Frame
    // 기본 brush는 흰 사각형이라 그대로 두면 창 전체가 흰색이 되고 밝은 글자·아이콘이 보이지
    // 않는다.
    if (auto cleared = host.Value()->SetStyleBrush(StyleBrush::None()); !cleared) {
        return cleared;
    }

    // 표본 칸은 창 집합에 달기 전에 잡는다. 데움 프레임도 측정과 같은 경로로 행을 쌓고, 측정
    // 직전에 Clear로 비운다(데움이 칸을 채우면 창 집합이 더 쌓지 않는다).
    FrameSamples samples(desc.allocator);
    if (auto reserved = samples.Reserve(desc.frames); !reserved) {
        return reserved;
    }

    UiWindowSet windows(desc.allocator, desc.renderer, {}, desc.icons, {});
    windows.SetFontText(&desc.font);
    windows.SetFrameSamples(&samples);
    auto added = windows.Add(Move(window.Value()), host.Value(), BudgetWindowTitle);
    if (!added) {
        Log::Error(LogUiDemo, "The budget window could not be added ({Error})",
                   ErrorCodeName(added.Error()));
        return Result<void>::Failure(added.Error());
    }

    Array<render::RenderNotice> notices(desc.allocator);
    Array<double> modelTimes(desc.allocator);
    Array<double> gameTimes(desc.allocator);
    BudgetRun run{desc,    scene,          windows, *added.Value(), *host.Value(), samples,
                  counted, shaper.Value(), notices, modelTimes,     gameTimes};
    for (uint32 caseIndex = 0; caseIndex < scene.CaseCount(); ++caseIndex) {
        if (!results.TryPushBack(BudgetCaseResult{})) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        if (auto measured = MeasureBudgetCase(run, caseIndex, results[results.Size() - 1]);
            !measured) {
            return measured;
        }

        // 측정 중에 잠겼다 풀린 경우를 경우마다 잡는다(50.2절 "실행 조건").
        if (!BudgetSessionUnlocked("after a measured case")) {
            return Result<void>::Failure(ErrorCode::NotReady);
        }
    }

    // 창을 닫기 전에 lane이 창 표면을 다 쓰게 한다.
    return DrainBudgetLane(desc.lane);
}

} // namespace

render::GpuTraceSettings BudgetGpuTraceSettings() noexcept {
    render::GpuTraceSettings settings;
    settings.markers = false;
    settings.timestamps = true;
    // calibration은 세션 첫 프레임에서 한 번만 한다. D3D11 CalibrateClocks는 GPU idle을 기다리므로
    // 측정 중에 돌면 그 프레임의 렌더 lane UI가 커진다(50.2절 "완료 통지").
    settings.calibrationIntervalFrames = NumericLimits<uint32>::Max();
    settings.queueId = BudgetGpuQueueId;
    return settings;
}

int RunUiBudget(const BudgetRunDesc& desc) noexcept {
    BudgetSceneId id = BudgetSceneId::Game;
    const BudgetSceneEntry* entry = FindBudgetScene(desc.scene, id);
    if (!entry || desc.frames == 0) {
        Log::Error(LogUiDemo,
                   "Unknown budget scene '{Scene}' or zero frames (scenes: Game, "
                   "Editor, VirtualList, GameWidget, EditorWidget, VirtualListWidget)",
                   desc.scene);
        return BudgetArgumentExitCode;
    }

    if (!CheckBudgetConditions(desc)) {
        return BudgetFailedExitCode;
    }

    // 장면이 짓는 메모리를 세는 allocator다. 장면보다 먼저 만들어 장면이 다 놓은 뒤 부서진다.
    BudgetCountingAllocator counted(desc.allocator);
    auto scene = MakeBudgetScene(desc.allocator, id);
    if (!scene) {
        Log::Error(LogUiDemo, "The budget scene could not be made ({Error})",
                   ErrorCodeName(scene.Error()));
        return BudgetFailedExitCode;
    }

    if (!platform::MakeDirectoryTree(platform::PhysicalFileSystem(), BudgetDirectory.Data(),
                                     BudgetDirectory.ByteCount())) {
        Log::Error(LogUiDemo, "The budget directory '{Directory}' could not be created",
                   BudgetDirectory);
        return BudgetFailedExitCode;
    }

    TraceSession trace;
    TraceSessionSettings traceSettings;
    traceSettings.allocator = &desc.allocator;
    Result<void> traced = trace.Start(traceSettings);
    if (traced) {
        auto output = trace.AttachFileOutput(entry->tracePath);
        traced = output ? trace.SetChannelEnabled(TraceCpuChannel, true)
                        : Result<void>::Failure(output.Error());
    }

    // GPU 채널은 이 세션에 등록해 켠다(장부가 세션마다 queue 정의를 다시 쓴다).
    if (traced) {
        traced = render::RegisterGpuTraceTypes(trace);
    }

    if (traced) {
        traced = trace.SetChannelEnabled(render::GpuTraceChannel, true);
    }

    if (!traced) {
        Log::Error(LogUiDemo, "The budget trace session could not start ({Error})",
                   ErrorCodeName(traced.Error()));
        return BudgetFailedExitCode;
    }

    Array<BudgetCaseResult> results(desc.allocator);
    const bool measured =
        static_cast<bool>(MeasureBudgetScene(desc, *scene.Value(), counted, results));
    trace.Stop();
    // 결과의 GPU pass 이름이 이 모델을 가리킨다 — 결과를 쓸 때까지 산다.
    TraceModel model(desc.allocator);
    if (!measured || !ReadBudgetTrace(desc, *entry, model, results.View())) {
        return BudgetFailedExitCode;
    }

    const BudgetRunInfo info{.scene = entry->name,
                             .backend = StringView(graphics::BackendName(desc.device.backend)),
                             .adapter = desc.device.adapterName,
                             .configuration = "Development",
                             .threadLane = !desc.inlineLane,
                             .warmupFrames = BudgetWarmupFrames,
                             .minimumWarmupMilliseconds = BudgetWarmupMinimumMilliseconds,
                             .frames = desc.frames,
                             .width = BudgetWindowWidth,
                             .height = BudgetWindowHeight,
                             .scale = BudgetRequiredScale,
                             .comparisonGroup = scene.Value()->ComparisonGroup()};
    const BudgetTargets targets = scene.Value()->Targets();
    LogBudget(info, results.View());
    const bool passed = JudgeBudget(info, targets, results.View());
    if (!WriteBudgetReport(desc.allocator, BudgetDirectory, entry->reportFile, info, targets,
                           results.View(), passed)) {
        return BudgetFailedExitCode;
    }

    if (desc.inlineLane) {
        Log::Warning(LogUiDemo, "The budget ran with --lane=inline; the result is for reference "
                                "and was not judged");
        return 0;
    }

    if (passed) {
        Log::Info(LogUiDemo, "Budget {Scene}: all targets met", entry->name);
    }

    return passed ? 0 : BudgetFailedExitCode;
}

} // namespace rocks::ui::budget
