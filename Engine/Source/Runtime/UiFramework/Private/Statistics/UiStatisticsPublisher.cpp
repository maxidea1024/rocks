#include <TraceCapture/TraceCounter.h>
#include <UiCore/CacheRoot.h>
#include <UiCore/DrawBatch.h>
#include <UiCore/Rendering/SurfaceRecorder.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Statistics/UiStatisticsPublisher.h>

namespace rocks::ui {

namespace {

// 무효화 통계는 이유 순서 그대로 앞에서부터 놓인다.
static_assert(static_cast<usize>(UiStatistic::InvalidationsLayout) ==
              static_cast<usize>(InvalidationReason::Layout));
static_assert(static_cast<usize>(UiStatistic::InvalidationsVolatility) ==
              static_cast<usize>(InvalidationReason::Volatility));

// UiStatistic 순서다.
TraceCounter Counters[] = {
    {"ui.invalidations.layout", TraceCounterKind::Integer},
    {"ui.invalidations.arrangement", TraceCounterKind::Integer},
    {"ui.invalidations.paint", TraceCounterKind::Integer},
    {"ui.invalidations.paint_plan", TraceCounterKind::Integer},
    {"ui.invalidations.volatility", TraceCounterKind::Integer},
    {"ui.paint.calls", TraceCounterKind::Integer},
    {"ui.paint.overlay_calls", TraceCounterKind::Integer},
    {"ui.paint.rebuilds", TraceCounterKind::Integer},
    {"ui.paint.reused_branches", TraceCounterKind::Integer},
    {"ui.paint.reused_entries", TraceCounterKind::Integer},
    {"ui.retained.targets", TraceCounterKind::Integer},
    {"ui.retained.captures", TraceCounterKind::Integer},
    {"ui.list.rows", TraceCounterKind::Integer},
    {"ui.batch.commands", TraceCounterKind::Integer},
    {"ui.batch.vertices", TraceCounterKind::Integer},
    {"ui.clip.commands", TraceCounterKind::Integer},
    {"ui.clip.zones", TraceCounterKind::Integer},
};
static_assert(sizeof(Counters) / sizeof(Counters[0]) == UiStatisticCount);

} // namespace

UiStatisticsPublisher::~UiStatisticsPublisher() noexcept {
    Withdraw();
}

void UiStatisticsPublisher::Withdraw() noexcept {
    Publish({});
}

void UiStatisticsPublisher::PublishFrame(const Application& app, const SurfaceRecorder* surfaces,
                                         const DrawBatch& batch) noexcept {
    UiFrameStatistics next;
    const InvalidationCounts now = app.Invalidations();
    for (usize reason = 0; reason < InvalidationReasonCount; ++reason) {
        // 다른 Application으로 바뀌어 누계가 줄었으면 새 누계가 곧 새로 들어온 수다.
        const uint64 seen = seen_.values[reason] <= now.values[reason] ? seen_.values[reason] : 0;
        next.values[reason] = now.values[reason] - seen;
    }

    seen_ = now;

    const PaintCacheStats& paint = app.LastPaintUpdate();
    next.Set(UiStatistic::PaintCalls, paint.paintCalls);
    next.Set(UiStatistic::PaintOverlayCalls, paint.overlayCalls);
    next.Set(UiStatistic::PaintRebuilds, paint.rebuilt ? 1 : 0);
    next.Set(UiStatistic::PaintReusedBranches, paint.reusedBranches);
    next.Set(UiStatistic::PaintReusedEntries, paint.reusedEntries);
    if (surfaces) {
        next.Set(UiStatistic::RetainedTargets, surfaces->RenderTargetCount());
        next.Set(UiStatistic::RetainedCaptures, surfaces->LastCaptureCount());
    }

    next.Set(UiStatistic::ListRows, app.AttachedListRows());
    uint64 clipped = 0;
    for (const DrawCommand& command : batch.Commands()) {
        clipped += command.hasClip ? 1 : 0;
    }

    next.Set(UiStatistic::BatchCommands, batch.Commands().Size());
    next.Set(UiStatistic::BatchVertices, batch.Vertices().Size());
    next.Set(UiStatistic::ClipCommands, clipped);
    next.Set(UiStatistic::ClipZones, batch.ClipZones().Size());
    Publish(next);
}

void UiStatisticsPublisher::PublishIdle() noexcept {
    UiFrameStatistics next = published_;
    for (usize index = 0; index < UiStatisticCount; ++index) {
        if (IsPerFrame(static_cast<UiStatistic>(index))) {
            next.values[index] = 0;
        }
    }

    Publish(next);
}

const char* UiStatisticsPublisher::CounterName(UiStatistic statistic) noexcept {
    return Counters[static_cast<usize>(statistic)].Name();
}

int64 UiStatisticsPublisher::CounterValue(UiStatistic statistic) noexcept {
    return Counters[static_cast<usize>(statistic)].Value();
}

void UiStatisticsPublisher::Publish(const UiFrameStatistics& next) noexcept {
    for (usize index = 0; index < UiStatisticCount; ++index) {
        const int64 delta =
            static_cast<int64>(next.values[index]) - static_cast<int64>(published_.values[index]);
        if (delta != 0) {
            Counters[index].Add(delta);
        }
    }

    published_ = next;
}

} // namespace rocks::ui
