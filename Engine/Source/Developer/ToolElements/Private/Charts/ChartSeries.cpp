#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <ToolElements/Charts/ChartSeries.h>

namespace rocks::ui {

namespace {

constexpr LogCategory LogChartSeries{"UiFramework.Charts"};

} // namespace

ChartSeries::ChartSeries(Allocator& allocator) noexcept : name_(allocator) {
}

Result<void> ChartSeries::SetName(StringView name) noexcept {
    return name_.TryAssign(name);
}

StringView ChartSeries::Name() const noexcept {
    return name_.View();
}

Result<void> ChartSeries::SetPoints(Span<const ChartPoint> points, uint64 revision) noexcept {
    for (usize i = 0; i < points.Size(); ++i) {
        const ChartPoint& point = points[i];
        const bool bad = !math::IsFinite(point.x) || platform::PlatformMath::IsInfinite(point.y) ||
                         (i > 0 && point.x < points[i - 1].x);
        if (bad) {
            Log::Warning(LogChartSeries,
                         "Chart series {Name} rejected its points: point {Index} is not finite or "
                         "x decreases",
                         name_.View(), i);
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }
    }

    points_ = points;
    revision_ = revision;
    return Result<void>::Success();
}

Span<const ChartPoint> ChartSeries::Points() const noexcept {
    return points_;
}

uint64 ChartSeries::Revision() const noexcept {
    return revision_;
}

bool ChartSeries::ValueRange(double& min, double& max) const noexcept {
    bool found = false;
    for (const ChartPoint& point : points_) {
        if (math::IsNaN(point.y)) {
            continue;
        }

        min = found ? math::Min(min, point.y) : point.y;
        max = found ? math::Max(max, point.y) : point.y;
        found = true;
    }

    return found;
}

} // namespace rocks::ui
