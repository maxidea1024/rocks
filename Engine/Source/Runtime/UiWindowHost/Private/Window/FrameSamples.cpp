#include <UiWindowHost/Window/FrameSamples.h>

#include <Core/Algorithms.h>

namespace rocks::ui {

namespace {

constexpr double FrameMedianRank = 0.50;
constexpr double FrameHighRank = 0.95;

double FrameNearestRank(Span<const double> sorted, double fraction) noexcept {
    const usize count = sorted.Size();
    // 순위 = ceil(fraction × n)이다(정수 연산 — 0.95 × 600 같은 경계에서 부동소수 오차를 피한다).
    const auto scaled = static_cast<usize>(fraction * 100.0 + 0.5);
    usize rank = (scaled * count + 99) / 100;
    rank = rank == 0 ? 1 : rank;
    return sorted[rank - 1];
}

} // namespace

FramePercentiles ComputeFramePercentiles(Span<double> values) noexcept {
    if (values.IsEmpty()) {
        return {};
    }

    algo::Sort(values);
    const Span<const double> sorted(values.Data(), values.Size());
    return {FrameNearestRank(sorted, FrameMedianRank), FrameNearestRank(sorted, FrameHighRank),
            sorted[sorted.Size() - 1]};
}

FrameSamples::FrameSamples(Allocator& allocator) noexcept : rows_(allocator), scratch_(allocator) {
}

Result<void> FrameSamples::Reserve(uint32 frames) noexcept {
    if (frames == 0) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    rows_.Clear();
    scratch_.Clear();
    capacity_ = 0;
    if (auto reserved = rows_.TryReserve(frames); !reserved) {
        return reserved;
    }

    if (auto reserved = scratch_.TryReserve(frames); !reserved) {
        return reserved;
    }

    capacity_ = frames;
    return Result<void>::Success();
}

void FrameSamples::Clear() noexcept {
    rows_.Clear();
}

Result<void> FrameSamples::Add(const FrameSampleRow& row) noexcept {
    if (rows_.Size() >= capacity_) {
        return Result<void>::Failure(ErrorCode::CapacityExceeded);
    }

    return rows_.TryPushBack(row);
}

usize FrameSamples::Count() const noexcept {
    return rows_.Size();
}

bool FrameSamples::IsFull() const noexcept {
    return capacity_ != 0 && rows_.Size() >= capacity_;
}

const FrameSampleRow& FrameSamples::Row(usize index) const noexcept {
    return rows_[index];
}

FramePercentiles FrameSamples::Stage(FrameStage stage) noexcept {
    scratch_.Clear();
    if (stage >= FrameStage::Count) {
        return {};
    }

    for (const FrameSampleRow& row : rows_) {
        // Reserve가 행 수만큼 잡았으므로 실패하지 않는다.
        (void)scratch_.TryPushBack(row.stages[static_cast<usize>(stage)]);
    }

    return ComputeFramePercentiles(scratch_.View());
}

FramePercentiles FrameSamples::UiCpu() noexcept {
    scratch_.Clear();
    for (const FrameSampleRow& row : rows_) {
        (void)scratch_.TryPushBack(UiCpuOf(row));
    }

    return ComputeFramePercentiles(scratch_.View());
}

double FrameSamples::UiCpuOf(const FrameSampleRow& row) noexcept {
    double total = 0;
    for (usize stage = 0; stage < FrameStageCount; ++stage) {
        if (stage != static_cast<usize>(FrameStage::SlotWait)) {
            total += row.stages[stage];
        }
    }

    return total;
}

} // namespace rocks::ui
