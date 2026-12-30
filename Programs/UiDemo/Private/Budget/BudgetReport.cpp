#include "BudgetReport.h"

#include "../DemoLog.h"

#include <Core/AtomicFileWrite.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Text/Json.h>
#include <Core/Text/StringBuilder.h>
#include <Platform/File.h>
#include <UiFramework/Statistics/UiStatisticsPublisher.h>

namespace rocks::ui::budget {

namespace {

// 결과 JSON의 단계 이름이다(FrameStage 순서).
constexpr StringView BudgetStageNames[] = {"Input",   "Layout", "Record", "PaintCache",
                                           "Regions", "Batch",  "Submit", "SlotWait"};
static_assert(sizeof(BudgetStageNames) / sizeof(BudgetStageNames[0]) == FrameStageCount);
// 비교 묶음 상대 시간 판정의 비와 절대 여유(ms)다(50.2절 "시간 판정").
constexpr double BudgetScaleRatio = 1.25;
constexpr double BudgetScaleSlackMilliseconds = 0.05;
// 결과 JSON을 담는 builder의 객체 안 크기다.
constexpr usize BudgetReportInlineBytes = 4096;

bool JudgeBudgetCase(const BudgetTargets& targets, const BudgetCaseResult& result) noexcept {
    bool passed = true;
    if (result.expectedPaintingElements != 0 &&
        result.paintingElements != result.expectedPaintingElements) {
        Log::Error(LogUiDemo, "Budget case {Case}: {Count} painting elements, expected {Expected}",
                   result.name, result.paintingElements, result.expectedPaintingElements);
        passed = false;
    }

    if (targets.gameUi > 0.0 && result.gameUi.p95 > targets.gameUi) {
        Log::Error(
            LogUiDemo,
            "Budget case {Case}: game lane UI CPU p95 {Value:.3f} ms exceeds {Target:.3f} ms",
            result.name, result.gameUi.p95, targets.gameUi);
        passed = false;
    }

    if (targets.laneUi > 0.0 && result.laneUi.p95 > targets.laneUi) {
        Log::Error(LogUiDemo,
                   "Budget case {Case}: render lane UI CPU p95 {Value:.3f} ms exceeds {Target:.3f} "
                   "ms",
                   result.name, result.laneUi.p95, targets.laneUi);
        passed = false;
    }

    if (targets.gpu > 0.0 && result.gpuBusy.p95 > targets.gpu) {
        Log::Error(LogUiDemo,
                   "Budget case {Case}: GPU busy time p95 {Value:.3f} ms exceeds {Target:.3f} ms",
                   result.name, result.gpuBusy.p95, targets.gpu);
        passed = false;
    }

    return passed;
}

bool JudgeBudgetCounts(const BudgetCaseResult& result, uint32 frames) noexcept {
    const ListViewStats& stats = result.listStats;
    bool passed = true;
    // 보기가 움직이지 않으면 세 크기가 모두 0으로 같아 통과해 버리므로 먼저 본다(50.2절).
    if (stats.rowsReused < frames || stats.rowsCreated != 0) {
        Log::Error(LogUiDemo,
                   "Budget case {Case}: the view did not scroll by reusing rows (reused {Reused} "
                   "for {Frames} frames, created {Created})",
                   result.name, stats.rowsReused, frames, stats.rowsCreated);
        passed = false;
    }

    if (stats.refreshes != 0 || stats.topRebuilds != 0 || stats.hierarchyRebuilds != 0) {
        Log::Error(LogUiDemo,
                   "Budget case {Case}: scrolling ran item-count work (Refresh {Refreshes}, "
                   "RebuildTops {Tops}, RebuildHierarchy {Hierarchy})",
                   result.name, stats.refreshes, stats.topRebuilds, stats.hierarchyRebuilds);
        passed = false;
    }

    return passed;
}

// 끝에 덧붙이는 목록(Editor Output Log)의 횟수다(50.6절 UB3a): 프레임마다 새 줄이 RefreshItems로
// 들어오고(Refresh 0), 끝을 따라가며 맨 위 행을 반납해 다시 쓴다(새로 만든 행 0).
bool JudgeBudgetAppendCounts(const BudgetCaseResult& result, uint32 frames) noexcept {
    const ListViewStats& stats = result.listStats;
    if (stats.refreshes == 0 && stats.rowsCreated == 0 && stats.itemRefreshes >= frames) {
        return true;
    }

    Log::Error(LogUiDemo,
               "Budget case {Case}: appended lines rebuilt the list (Refresh {Refreshes}, rows "
               "created {Created}, RefreshItems {ItemRefreshes} for {Frames} frames)",
               result.name, stats.refreshes, stats.rowsCreated, stats.itemRefreshes, frames);
    return false;
}

// 크기끼리 견줄 할당 수다. 잰 높이 표 성장은 잰 키 수(스크롤 거리)에 비례하고 항목 수와 무관해
// 뺀다(50.6절 UB3b — 항목 100은 데움 동안 모든 키를 재어 측정 중에 표가 자라지 않는다).
uint64 BudgetComparableAllocations(const BudgetCaseResult& result) noexcept {
    return result.allocations - result.listStats.heightCacheGrowths;
}

// 묶음(같은 보기, 크기 오름차순)의 횟수가 크기마다 같고 시간이 크기에 비례하지 않는지 본다.
bool JudgeBudgetGroup(Span<const BudgetCaseResult> group, uint32 frames) noexcept {
    bool passed = true;
    const BudgetCaseResult& smallest = group[0];
    const BudgetCaseResult& largest = group[group.Size() - 1];
    for (const BudgetCaseResult& result : group) {
        passed = JudgeBudgetCounts(result, frames) && passed;
        if (result.listStats.rowsCreated != smallest.listStats.rowsCreated ||
            result.listStats.rowsReused != smallest.listStats.rowsReused ||
            BudgetComparableAllocations(result) != BudgetComparableAllocations(smallest)) {
            Log::Error(LogUiDemo,
                       "Budget case {Case}: rows created {Created}, reused {Reused}, allocations "
                       "{Allocations} (without height cache growth) differ from {Smallest} "
                       "({SmallCreated}, {SmallReused}, {SmallAllocations})",
                       result.name, result.listStats.rowsCreated, result.listStats.rowsReused,
                       BudgetComparableAllocations(result), smallest.name,
                       smallest.listStats.rowsCreated, smallest.listStats.rowsReused,
                       BudgetComparableAllocations(smallest));
            passed = false;
        }
    }

    const double limit = smallest.gameUi.p95 * BudgetScaleRatio + BudgetScaleSlackMilliseconds;
    if (largest.gameUi.p95 > limit) {
        Log::Error(LogUiDemo,
                   "Budget case {Case}: game lane UI CPU p95 {Value:.3f} ms exceeds {Limit:.3f} ms "
                   "(from {Smallest})",
                   largest.name, largest.gameUi.p95, limit, smallest.name);
        passed = false;
    }

    return passed;
}

void WriteBudgetPercentiles(JsonWriter& writer, StringView key,
                            const FramePercentiles& value) noexcept {
    (void)writer.Key(key);
    (void)writer.BeginObject();
    (void)writer.Key("p50");
    (void)writer.Double(value.p50);
    (void)writer.Key("p95");
    (void)writer.Double(value.p95);
    (void)writer.Key("max");
    (void)writer.Double(value.maximum);
    (void)writer.EndObject();
}

void WriteBudgetCase(JsonWriter& writer, const BudgetCaseResult& result) noexcept {
    (void)writer.BeginObject();
    (void)writer.Key("name");
    (void)writer.String(result.name);
    (void)writer.Key("paintingElements");
    (void)writer.UInt64(result.paintingElements);
    (void)writer.Key("expectedPaintingElements");
    (void)writer.UInt64(result.expectedPaintingElements);
    (void)writer.Key("warmupIdleFrames");
    (void)writer.UInt64(result.warmupIdleFrames);
    // 다른 프로세스 부하는 읽지 못한 플랫폼이면 null이다(50.6절 UB3c).
    (void)writer.Key("otherCpuLoad");
    if (result.cpuLoadKnown) {
        (void)writer.Double(result.otherCpuLoad);
    } else {
        (void)writer.Null();
    }

    (void)writer.Key("otherCpuLoadPeak");
    if (result.cpuLoadKnown) {
        (void)writer.Double(result.otherCpuLoadPeak);
    } else {
        (void)writer.Null();
    }

    (void)writer.Key("otherCpuLoadIntervals");
    if (result.cpuLoadKnown) {
        (void)writer.UInt64(result.otherCpuLoadIntervals);
    } else {
        (void)writer.Null();
    }

    (void)writer.Key("otherCpuLoadWindowMs");
    if (result.cpuLoadKnown) {
        (void)writer.Double(result.otherCpuLoadWindowMilliseconds);
    } else {
        (void)writer.Null();
    }

    WriteBudgetPercentiles(writer, "gameUi", result.gameUi);
    WriteBudgetPercentiles(writer, "modelUpdate", result.modelUpdate);
    (void)writer.Key("stages");
    (void)writer.BeginObject();
    for (usize stage = 0; stage < FrameStageCount; ++stage) {
        WriteBudgetPercentiles(writer, BudgetStageNames[stage], result.stages[stage]);
    }

    (void)writer.EndObject();
    WriteBudgetPercentiles(writer, "laneUi", result.laneUi);
    WriteBudgetPercentiles(writer, "laneBuild", result.laneBuild);
    WriteBudgetPercentiles(writer, "laneResidual", result.laneResidual);
    (void)writer.Key("laneFrames");
    (void)writer.BeginObject();
    (void)writer.Key("first");
    (void)writer.UInt64(result.frames.first);
    (void)writer.Key("last");
    (void)writer.UInt64(result.frames.last);
    (void)writer.EndObject();
    (void)writer.Key("gpu");
    (void)writer.BeginObject();
    WriteBudgetPercentiles(writer, "busy", result.gpuBusy);
    WriteBudgetPercentiles(writer, "span", result.gpuSpan);
    (void)writer.Key("recordingsPerFrame");
    (void)writer.Double(result.recordingsPerFrame);
    (void)writer.Key("timestampInvalid");
    (void)writer.UInt64(result.timestampInvalid);
    (void)writer.Key("passes");
    (void)writer.BeginArray();
    for (usize index = 0; index < result.gpuPassCount; ++index) {
        (void)writer.BeginObject();
        (void)writer.Key("name");
        (void)writer.String(result.gpuPasses[index].name);
        (void)writer.Key("p95");
        (void)writer.Double(result.gpuPasses[index].p95);
        (void)writer.EndObject();
    }

    (void)writer.EndArray();
    (void)writer.EndObject();
    (void)writer.Key("ui");
    (void)writer.BeginObject();
    for (usize index = 0; index < UiStatisticCount; ++index) {
        (void)writer.Key(UiStatisticsPublisher::CounterName(static_cast<UiStatistic>(index)));
        (void)writer.BeginObject();
        (void)writer.Key("average");
        (void)writer.Double(result.ui.Average(index));
        (void)writer.Key("max");
        (void)writer.UInt64(result.ui.maximums[index]);
        (void)writer.EndObject();
    }

    (void)writer.EndObject();
    if (result.counted) {
        const ListViewStats& stats = result.listStats;
        (void)writer.Key("list");
        (void)writer.BeginObject();
        (void)writer.Key("rowsCreated");
        (void)writer.UInt64(stats.rowsCreated);
        (void)writer.Key("rowsReused");
        (void)writer.UInt64(stats.rowsReused);
        (void)writer.Key("refreshes");
        (void)writer.UInt64(stats.refreshes);
        (void)writer.Key("itemRefreshes");
        (void)writer.UInt64(stats.itemRefreshes);
        (void)writer.Key("rowsKept");
        (void)writer.UInt64(stats.rowsKept);
        (void)writer.Key("topRebuilds");
        (void)writer.UInt64(stats.topRebuilds);
        (void)writer.Key("hierarchyRebuilds");
        (void)writer.UInt64(stats.hierarchyRebuilds);
        (void)writer.Key("heightCacheGrowths");
        (void)writer.UInt64(stats.heightCacheGrowths);
        (void)writer.Key("allocations");
        (void)writer.UInt64(result.allocations);
        (void)writer.EndObject();
    }

    (void)writer.EndObject();
}

} // namespace

bool JudgeBudget(const BudgetRunInfo& info, const BudgetTargets& targets,
                 Span<const BudgetCaseResult> cases) noexcept {
    if (!info.threadLane) {
        return true;
    }

    bool passed = true;
    const usize group = info.comparisonGroup;
    for (const BudgetCaseResult& result : cases) {
        passed = JudgeBudgetCase(targets, result) && passed;
        // 묶음이 없는 장면의 센 보기(Editor Output Log)도 항목 수 비례 일을 하지 않아야
        // 한다(50.6절).
        if (result.counted && group == 0) {
            passed = JudgeBudgetAppendCounts(result, info.frames) && passed;
        }
    }

    if (group != 0) {
        for (usize first = 0; first + group <= cases.Size(); first += group) {
            passed = JudgeBudgetGroup(cases.Slice(first, group), info.frames) && passed;
        }
    }

    return passed;
}

void LogBudget(const BudgetRunInfo& info, Span<const BudgetCaseResult> cases) noexcept {
    for (const BudgetCaseResult& result : cases) {
        Log::Info(LogUiDemo,
                  "Budget {Scene}/{Case}: game lane UI CPU p50 {GameP50:.3f} p95 {GameP95:.3f} max "
                  "{GameMax:.3f} ms, slot wait p95 {WaitP95:.3f} ms, render lane UI CPU p50 "
                  "{LaneP50:.3f} p95 {LaneP95:.3f} max {LaneMax:.3f} ms, painting elements "
                  "{Elements}",
                  info.scene, result.name, result.gameUi.p50, result.gameUi.p95,
                  result.gameUi.maximum,
                  result.stages[static_cast<usize>(FrameStage::SlotWait)].p95, result.laneUi.p50,
                  result.laneUi.p95, result.laneUi.maximum, result.paintingElements);
        Log::Info(LogUiDemo,
                  "Budget {Scene}/{Case}: model update p95 {ModelP95:.3f} ms, render lane build "
                  "p95 {BuildP95:.3f} ms, submit/present p95 {ResidualP95:.3f} ms, GPU busy p50 "
                  "{GpuP50:.3f} p95 {GpuP95:.3f} max {GpuMax:.3f} ms, GPU frame span p95 "
                  "{SpanP95:.3f} ms, device recordings per frame {Recordings:.2f}, invalid "
                  "timestamps {Invalid}",
                  info.scene, result.name, result.modelUpdate.p95, result.laneBuild.p95,
                  result.laneResidual.p95, result.gpuBusy.p50, result.gpuBusy.p95,
                  result.gpuBusy.maximum, result.gpuSpan.p95, result.recordingsPerFrame,
                  result.timestampInvalid);
        const auto average = [&result](UiStatistic statistic) noexcept {
            return result.ui.Average(static_cast<usize>(statistic));
        };
        Log::Info(LogUiDemo,
                  "Budget {Scene}/{Case}: per frame average paint calls {Paints:.1f}, rebuilds "
                  "{Rebuilds:.2f}, reused branches {Branches:.1f}, layout invalidations "
                  "{Layouts:.1f}, paint invalidations {PaintInvalidations:.1f}, retained captures "
                  "{Captures:.2f} of {Targets:.0f} targets, list rows {Rows:.0f}, commands "
                  "{Commands:.1f}, vertices {Vertices:.0f}, clipped commands {Clipped:.1f}",
                  info.scene, result.name, average(UiStatistic::PaintCalls),
                  average(UiStatistic::PaintRebuilds), average(UiStatistic::PaintReusedBranches),
                  average(UiStatistic::InvalidationsLayout),
                  average(UiStatistic::InvalidationsPaint), average(UiStatistic::RetainedCaptures),
                  average(UiStatistic::RetainedTargets), average(UiStatistic::ListRows),
                  average(UiStatistic::BatchCommands), average(UiStatistic::BatchVertices),
                  average(UiStatistic::ClipCommands));
        if (result.cpuLoadKnown && result.otherCpuLoadIntervals == 0) {
            Log::Info(LogUiDemo,
                      "Budget {Scene}/{Case}: other processes used {Load:.3f} of the machine CPU "
                      "time in {Window:.0f} ms (no full interval, so the peak is the average; "
                      "{Idle} idle warm-up frames)",
                      info.scene, result.name, result.otherCpuLoad,
                      result.otherCpuLoadWindowMilliseconds, result.warmupIdleFrames);
        } else if (result.cpuLoadKnown) {
            Log::Info(LogUiDemo,
                      "Budget {Scene}/{Case}: other processes used {Load:.3f} of the machine CPU "
                      "time in {Window:.0f} ms (peak {Peak:.3f} over {Intervals} full intervals; "
                      "{Idle} idle warm-up frames)",
                      info.scene, result.name, result.otherCpuLoad,
                      result.otherCpuLoadWindowMilliseconds, result.otherCpuLoadPeak,
                      result.otherCpuLoadIntervals, result.warmupIdleFrames);
        }

        for (usize index = 0; index < result.gpuPassCount; ++index) {
            Log::Info(LogUiDemo, "Budget {Scene}/{Case}: GPU pass {Pass} p95 {P95:.3f} ms",
                      info.scene, result.name, result.gpuPasses[index].name,
                      result.gpuPasses[index].p95);
        }

        if (result.counted) {
            const ListViewStats& stats = result.listStats;
            Log::Info(
                LogUiDemo,
                "Budget {Scene}/{Case}: rows created {Created}, reused {Reused}, kept {Kept}, "
                "Refresh {Refreshes}, RefreshItems {ItemRefreshes}, RebuildTops {Tops}, "
                "RebuildHierarchy {Hierarchy}, height cache growths {Growths}, allocations "
                "{Allocations}",
                info.scene, result.name, stats.rowsCreated, stats.rowsReused, stats.rowsKept,
                stats.refreshes, stats.itemRefreshes, stats.topRebuilds, stats.hierarchyRebuilds,
                stats.heightCacheGrowths, result.allocations);
        }
    }
}

Result<void> WriteBudgetReport(Allocator& allocator, StringView directory, StringView fileName,
                               const BudgetRunInfo& info, const BudgetTargets& targets,
                               Span<const BudgetCaseResult> cases, bool passed) noexcept {
    StringBuilder<BudgetReportInlineBytes> out(allocator);
    JsonWriter writer(out);
    (void)writer.BeginObject();
    (void)writer.Key("scene");
    (void)writer.String(info.scene);
    (void)writer.Key("device");
    (void)writer.BeginObject();
    (void)writer.Key("backend");
    (void)writer.String(info.backend);
    (void)writer.Key("adapter");
    (void)writer.String(info.adapter);
    (void)writer.EndObject();
    (void)writer.Key("configuration");
    (void)writer.String(info.configuration);
    (void)writer.Key("lane");
    (void)writer.String(info.threadLane ? StringView("Thread") : StringView("Inline"));
    (void)writer.Key("warmupFrames");
    (void)writer.UInt64(info.warmupFrames);
    (void)writer.Key("minimumWarmupMs");
    (void)writer.UInt64(info.minimumWarmupMilliseconds);
    (void)writer.Key("frames");
    (void)writer.UInt64(info.frames);
    (void)writer.Key("window");
    (void)writer.BeginObject();
    (void)writer.Key("width");
    (void)writer.UInt64(info.width);
    (void)writer.Key("height");
    (void)writer.UInt64(info.height);
    (void)writer.Key("scale");
    (void)writer.Float(info.scale);
    (void)writer.EndObject();
    (void)writer.Key("targets");
    (void)writer.BeginObject();
    (void)writer.Key("gameUiP95");
    (void)writer.Double(targets.gameUi);
    (void)writer.Key("laneUiP95");
    (void)writer.Double(targets.laneUi);
    (void)writer.Key("gpuP95");
    (void)writer.Double(targets.gpu);
    (void)writer.EndObject();
    (void)writer.Key("judged");
    (void)writer.Bool(info.threadLane);
    (void)writer.Key("passed");
    if (info.threadLane) {
        (void)writer.Bool(passed);
    } else {
        (void)writer.Null();
    }

    (void)writer.Key("cases");
    (void)writer.BeginArray();
    for (const BudgetCaseResult& result : cases) {
        WriteBudgetCase(writer, result);
    }

    (void)writer.EndArray();
    (void)writer.EndObject();
    if (auto finished = writer.Finish(); !finished) {
        Log::Error(LogUiDemo, "The budget report could not be written as JSON ({Error})",
                   ErrorCodeName(finished.Error()));
        return finished;
    }

    const StringView text = out.View();
    auto written = WriteFileAtomically(
        platform::PhysicalFileSystem(), allocator, directory, fileName,
        Span<const uint8>(reinterpret_cast<const uint8*>(text.Data()), text.ByteCount()));
    if (!written) {
        Log::Error(LogUiDemo, "'{Directory}/{File}' could not be saved ({Error})", directory,
                   fileName, ErrorCodeName(written.Error()));
        return Result<void>::Failure(written.Error());
    }

    return Result<void>::Success();
}

} // namespace rocks::ui::budget
