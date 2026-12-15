#include "BudgetRunner.h"

#include "../DemoLog.h"
#include "BudgetCountingAllocator.h"
#include "BudgetLaneFrames.h"
#include "BudgetReport.h"
#include "EditorBudgetScene.h"
#include "GameBudgetScene.h"
#include "VirtualListBudgetScene.h"

#include <Core/Diagnostics/Log.h>
#include <Core/FileRead.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/ScopeExit.h>
#include <Graphics/DeviceTypes.h>
#include <Localization/Loc.h>
#include <Platform/File.h>
#include <PlatformWindow/Window.h>
#include <RenderBase/RenderLane.h>
#include <TraceAnalysis/TraceModel.h>
#include <TraceCapture/TraceCpuScope.h>
#include <TraceCapture/TraceSession.h>
#include <UiCore/PaintList.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Layout/Frame.h>
#include <UiFramework/Lists/ListView.h>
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
// trace 파일 읽기 상한이다(600프레임 × 경우 9의 CPU 구간은 수십 MB 아래다).
constexpr uint64 BudgetTraceFileLimit = 1024ull * 1024 * 1024;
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
};

enum class BudgetSceneId : uint8 {
    Game,
    Editor,
    VirtualList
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
};

Result<void> StepBudgetFrames(BudgetRun& run, uint64 first, uint32 count) noexcept {
    for (uint64 frame = first; frame < first + count; ++frame) {
        if (auto updated = run.scene.Update(frame); !updated) {
            Log::Error(LogUiDemo, "The budget scene update failed at frame {Frame} ({Error})",
                       frame, ErrorCodeName(updated.Error()));
            return updated;
        }

        if (auto stepped = run.windows.Step(); !stepped) {
            Log::Error(LogUiDemo, "The budget window frame failed at frame {Frame} ({Error})",
                       frame, ErrorCodeName(stepped.Error()));
            return Result<void>::Failure(stepped.Error());
        }
    }

    return Result<void>::Success();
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
    if (auto warmed = StepBudgetFrames(run, 0, BudgetWarmupFrames); !warmed) {
        return warmed;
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
    if (auto reserved = run.samples.Reserve(run.desc.frames); !reserved) {
        return reserved;
    }

    if (auto drained = DrainBudgetLane(run.desc.lane); !drained) {
        return drained;
    }

    ListView* view = run.scene.CountedView();
    if (view) {
        view->ResetStats();
    }

    const uint64 allocationsBefore = run.counted.Allocations();
    {
        CpuScope measure(BudgetMeasureName);
        if (auto measured = StepBudgetFrames(run, BudgetWarmupFrames, run.desc.frames); !measured) {
            return measured;
        }

        // lane 구간이 측정 구간 안에서 끝나게 비운다.
        if (auto drained = DrainBudgetLane(run.desc.lane); !drained) {
            return drained;
        }
    }

    if (run.samples.Count() != run.desc.frames) {
        Log::Error(LogUiDemo, "The budget case {Case} recorded {Count} of {Frames} frames",
                   result.name, run.samples.Count(), run.desc.frames);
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

    result.gameUi = run.samples.UiCpu();
    if (view) {
        result.counted = true;
        result.listStats = view->Stats();
        result.allocations = run.counted.Allocations() - allocationsBefore;
    }

    return Result<void>::Success();
}

Result<void> ReadBudgetTrace(const BudgetRunDesc& desc, const BudgetSceneEntry& entry,
                             Span<BudgetCaseResult> results) noexcept {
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

    TraceModel model(desc.allocator);
    if (auto built = model.Build(bytes.View()); !built) {
        Log::Error(LogUiDemo, "The budget trace '{Path}' could not be analyzed ({Error})",
                   StringView(entry.tracePath), ErrorCodeName(built.Error()));
        return built;
    }

    Array<BudgetLaneFrame> frames(desc.allocator);
    Array<double> ui(desc.allocator);
    Array<double> residual(desc.allocator);
    for (usize index = 0; index < results.Size(); ++index) {
        BudgetCaseResult& result = results[index];
        if (auto read = ReadBudgetLaneFrames(model, static_cast<uint32>(index), frames); !read) {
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
        residual.Clear();
        for (const BudgetLaneFrame& frame : frames) {
            if (!ui.TryPushBack(frame.ui) || !residual.TryPushBack(frame.residual)) {
                return Result<void>::Failure(ErrorCode::OutOfMemory);
            }
        }

        result.laneUi = ComputeFramePercentiles(ui.View());
        result.laneResidual = ComputeFramePercentiles(residual.View());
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
    windowDesc.frame = platform::WindowFrame::System;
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

// 장면의 모든 경우를 잰다. trace 세션은 경우 앞뒤로 열려 있다.
Result<void> MeasureBudgetScene(const BudgetRunDesc& desc, BudgetScene& scene,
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

    FrameSamples samples(desc.allocator);
    BudgetCountingAllocator counted(desc.allocator);
    UiWindowSet windows(desc.allocator, desc.renderer, {}, desc.icons, {});
    windows.SetFontText(&desc.font);
    windows.SetFrameSamples(&samples);
    auto added = windows.Add(Move(window.Value()), host.Value(), BudgetWindowTitle);
    if (!added) {
        Log::Error(LogUiDemo, "The budget window could not be added ({Error})",
                   ErrorCodeName(added.Error()));
        return Result<void>::Failure(added.Error());
    }

    BudgetRun run{desc,          scene,   windows, *added.Value(),
                  *host.Value(), samples, counted, shaper.Value()};
    for (uint32 caseIndex = 0; caseIndex < scene.CaseCount(); ++caseIndex) {
        if (!results.TryPushBack(BudgetCaseResult{})) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        if (auto measured = MeasureBudgetCase(run, caseIndex, results[results.Size() - 1]);
            !measured) {
            return measured;
        }
    }

    // 창을 닫기 전에 lane이 창 표면을 다 쓰게 한다.
    return DrainBudgetLane(desc.lane);
}

} // namespace

int RunUiBudget(const BudgetRunDesc& desc) noexcept {
    BudgetSceneId id = BudgetSceneId::Game;
    const BudgetSceneEntry* entry = FindBudgetScene(desc.scene, id);
    if (!entry || desc.frames == 0) {
        Log::Error(LogUiDemo,
                   "Unknown budget scene '{Scene}' or zero frames (scenes: Game, "
                   "Editor, VirtualList)",
                   desc.scene);
        return BudgetArgumentExitCode;
    }

    if (!CheckBudgetConditions(desc)) {
        return BudgetFailedExitCode;
    }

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

    if (!traced) {
        Log::Error(LogUiDemo, "The budget trace session could not start ({Error})",
                   ErrorCodeName(traced.Error()));
        return BudgetFailedExitCode;
    }

    Array<BudgetCaseResult> results(desc.allocator);
    const bool measured = static_cast<bool>(MeasureBudgetScene(desc, *scene.Value(), results));
    trace.Stop();
    if (!measured || !BudgetSessionUnlocked("after measuring") ||
        !ReadBudgetTrace(desc, *entry, results.View())) {
        return BudgetFailedExitCode;
    }

    const BudgetRunInfo info{.scene = entry->name,
                             .backend = StringView(graphics::BackendName(desc.device.backend)),
                             .adapter = desc.device.adapterName,
                             .configuration = "Development",
                             .threadLane = !desc.inlineLane,
                             .warmupFrames = BudgetWarmupFrames,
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
