#include <Core/Math/MathUtility.h>
#include <ToolElements/Charts/Histogram.h>

namespace rocks::ui {

Result<HistogramResult> BuildHistogram(Span<const double> values, HistogramBins bins,
                                       Array<ChartPoint>& out) noexcept {
    out.Clear();
    const bool byCount = bins.count > 0;
    const bool byWidth = math::IsFinite(bins.width) && bins.width > 0;
    if (byCount == byWidth || bins.count > MaxHistogramBins) {
        return Result<HistogramResult>::Failure(ErrorCode::InvalidArgument);
    }

    const bool ranged = bins.min.HasValue();
    if (ranged != bins.max.HasValue() ||
        (ranged &&
         (!math::IsFinite(*bins.min) || !math::IsFinite(*bins.max) || !(*bins.min < *bins.max)))) {
        return Result<HistogramResult>::Failure(ErrorCode::InvalidArgument);
    }

    const auto counted = [&](double value) noexcept {
        return math::IsFinite(value) && (!ranged || (value >= *bins.min && value <= *bins.max));
    };
    HistogramResult result;
    double min = ranged ? *bins.min : 0;
    double max = ranged ? *bins.max : 0;
    bool found = false;
    for (double value : values) {
        if (!counted(value)) {
            ++result.skipped;
            continue;
        }

        if (!ranged) {
            min = found ? math::Min(min, value) : value;
            max = found ? math::Max(max, value) : value;
        }

        found = true;
    }

    if (!found) {
        return Result<HistogramResult>::Success(result);
    }

    const double range = max - min;
    usize count = bins.count;
    double width = bins.width;
    if (byCount) {
        // 범위가 0이면 칸 폭 1(값 하나가 한 칸)이다.
        width = range > 0 ? range / static_cast<double>(count) : 1.0;
    } else {
        const double needed = math::Floor(range / width) + 1;
        if (needed > static_cast<double>(MaxHistogramBins)) {
            return Result<HistogramResult>::Failure(ErrorCode::InvalidArgument);
        }

        count = static_cast<usize>(needed);
    }

    auto sized = out.TryResize(count);
    if (!sized) {
        return Result<HistogramResult>::Failure(sized.Error());
    }

    for (usize i = 0; i < count; ++i) {
        out[i] = {min + width * static_cast<double>(i), 0};
    }

    for (double value : values) {
        if (!counted(value)) {
            continue;
        }

        auto index = static_cast<usize>(math::Floor((value - min) / width));
        // 최대값은 마지막 칸에 든다.
        index = index < count ? index : count - 1;
        out[index].y += 1;
    }

    result.binWidth = width;
    return Result<HistogramResult>::Success(result);
}

} // namespace rocks::ui
