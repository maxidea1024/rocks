#include <UiBudgetAnalysis/BudgetGpuFrames.h>

namespace rocks::ui::budget {

namespace {

constexpr double BudgetGpuMillisecondsPerSecond = 1000.0;

bool IsBudgetGpuRangeValid(BudgetFrameRange range) noexcept {
    return range.first != 0 && range.first <= range.last;
}

bool IsBudgetGpuFrameInRange(BudgetFrameRange range, uint64 frame) noexcept {
    return frame >= range.first && frame <= range.last;
}

// 프레임 수(range.last − range.first + 1)만큼 칸을 0으로 잡는다.
template <typename T>
Result<void> ResizeBudgetGpuFrames(Array<T>& values, BudgetFrameRange range) noexcept {
    values.Clear();
    return values.TryResize(static_cast<usize>(range.last - range.first + 1));
}

} // namespace

Result<void> ReadBudgetGpuFrames(Span<const TraceModelGpuScope> scopes,
                                 Span<const TraceModelGpuFrame> gpuFrames, uint16 queue,
                                 BudgetFrameRange range, uint64 tickFrequency,
                                 Array<BudgetGpuFrame>& frames) noexcept {
    frames.Clear();
    if (!IsBudgetGpuRangeValid(range)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (tickFrequency == 0) {
        return Result<void>::Failure(ErrorCode::CorruptData);
    }

    if (auto resized = ResizeBudgetGpuFrames(frames, range); !resized) {
        return resized;
    }

    const double millisecondsPerTick =
        BudgetGpuMillisecondsPerSecond / static_cast<double>(tickFrequency);
    for (const TraceModelGpuFrame& record : gpuFrames) {
        if (record.queue != queue || !IsBudgetGpuFrameInRange(range, record.frame)) {
            continue;
        }

        if (record.endTick < record.beginTick) {
            return Result<void>::Failure(ErrorCode::CorruptData);
        }

        BudgetGpuFrame& frame = frames[static_cast<usize>(record.frame - range.first)];
        if (frame.records == 0 || record.beginTick < frame.beginTick) {
            frame.beginTick = record.beginTick;
        }

        if (frame.records == 0 || record.endTick > frame.endTick) {
            frame.endTick = record.endTick;
        }

        ++frame.records;
    }

    for (const TraceModelGpuScope& scope : scopes) {
        if (scope.queue != queue || scope.depth != 0 ||
            !IsBudgetGpuFrameInRange(range, scope.frame)) {
            continue;
        }

        if (scope.endTick < scope.beginTick) {
            return Result<void>::Failure(ErrorCode::CorruptData);
        }

        BudgetGpuFrame& frame = frames[static_cast<usize>(scope.frame - range.first)];
        frame.busy += static_cast<double>(scope.endTick - scope.beginTick) * millisecondsPerTick;
        ++frame.passes;
    }

    for (BudgetGpuFrame& frame : frames) {
        if (frame.records == 0) {
            frames.Clear();
            return Result<void>::Failure(ErrorCode::NotFound);
        }

        frame.span = static_cast<double>(frame.endTick - frame.beginTick) * millisecondsPerTick;
    }

    return Result<void>::Success();
}

Result<void> ReadBudgetGpuPassFrames(Span<const TraceModelGpuScope> scopes, uint16 queue,
                                     uint32 nameId, BudgetFrameRange range, uint64 tickFrequency,
                                     Array<double>& milliseconds) noexcept {
    milliseconds.Clear();
    if (!IsBudgetGpuRangeValid(range)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (tickFrequency == 0) {
        return Result<void>::Failure(ErrorCode::CorruptData);
    }

    if (auto resized = ResizeBudgetGpuFrames(milliseconds, range); !resized) {
        return resized;
    }

    const double millisecondsPerTick =
        BudgetGpuMillisecondsPerSecond / static_cast<double>(tickFrequency);
    for (const TraceModelGpuScope& scope : scopes) {
        if (scope.queue != queue || scope.nameId != nameId ||
            !IsBudgetGpuFrameInRange(range, scope.frame)) {
            continue;
        }

        if (scope.endTick < scope.beginTick) {
            milliseconds.Clear();
            return Result<void>::Failure(ErrorCode::CorruptData);
        }

        milliseconds[static_cast<usize>(scope.frame - range.first)] +=
            static_cast<double>(scope.endTick - scope.beginTick) * millisecondsPerTick;
    }

    return Result<void>::Success();
}

Result<void> ListBudgetGpuPassNames(Span<const TraceModelGpuScope> scopes, uint16 queue,
                                    BudgetFrameRange range, Array<uint32>& nameIds) noexcept {
    nameIds.Clear();
    if (!IsBudgetGpuRangeValid(range)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    for (const TraceModelGpuScope& scope : scopes) {
        if (scope.queue != queue || scope.depth != 0 ||
            !IsBudgetGpuFrameInRange(range, scope.frame) || nameIds.Contains(scope.nameId)) {
            continue;
        }

        if (auto added = nameIds.TryPushBack(scope.nameId); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

} // namespace rocks::ui::budget
