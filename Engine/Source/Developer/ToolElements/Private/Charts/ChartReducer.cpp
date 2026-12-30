#include <Base/NumericLimits.h>
#include <Core/Math/MathUtility.h>
#include <ToolElements/Charts/ChartReducer.h>

namespace rocks::ui {

namespace {

// 보이는 범위 [begin, end) — 앞뒤로 한 점씩 더 넣어 화면 밖과 잇는다.
void VisibleRange(Span<const ChartPoint> points, const ChartAxis& x, usize& begin,
                  usize& end) noexcept {
    const double start = x.Start();
    const double stop = x.End();
    usize low = 0;
    usize high = points.Size();
    while (low < high) {
        const usize middle = low + (high - low) / 2;
        if (points[middle].x < start) {
            low = middle + 1;
        } else {
            high = middle;
        }
    }

    begin = low > 0 ? low - 1 : 0;
    low = begin;
    high = points.Size();
    while (low < high) {
        const usize middle = low + (high - low) / 2;
        if (points[middle].x <= stop) {
            low = middle + 1;
        } else {
            high = middle;
        }
    }

    end = low < points.Size() ? low + 1 : points.Size();
}

// UE FGraphTrackBuilder의 연결선 줄이기 상태다.
class LineReducer {
public:
    LineReducer(const ChartAxis& x, ChartPolyline& out) noexcept
        : width_(static_cast<double>(x.Size())), out_(out) {
    }

    Result<void> Begin() noexcept {
        Reset();
        return out_.starts.TryPushBack(static_cast<uint32>(out_.points.Size()));
    }

    // 끊김: 지금 열을 내보내고 새 묶음을 연다(빈 묶음은 다시 쓴다).
    Result<void> Break() noexcept {
        auto flushed = Flush();
        if (!flushed) {
            return flushed;
        }

        Reset();
        const auto size = static_cast<uint32>(out_.points.Size());
        if (out_.starts[out_.starts.Size() - 1] == size) {
            return Result<void>::Success();
        }

        return out_.starts.TryPushBack(size);
    }

    Result<void> Add(double xPixel, float y) noexcept {
        if (rightDone_) {
            return Result<void>::Success();
        }

        const double x = math::Max(currentX_, math::Round(xPixel));
        if (x < 0) {
            currentX_ = x;
            lastY_ = y;
            hasLast_ = true;
            return Result<void>::Success();
        }

        if (x >= width_) {
            rightDone_ = true;
            if (!hasLast_) {
                return Result<void>::Success();
            }

            auto added = Flush();
            if (added) {
                added = Segment(currentX_, lastY_, x, y);
            }

            minY_ = maxY_ = y;
            return added;
        }

        if (x > currentX_) {
            Result<void> added = Result<void>::Success();
            if (hasLast_) {
                added = Flush();
                if (added) {
                    added = Segment(currentX_, lastY_, x, y);
                }
            }

            currentX_ = x;
            minY_ = maxY_ = lastY_ = y;
            hasLast_ = true;
            return added;
        }

        minY_ = math::Min(minY_, y);
        maxY_ = math::Max(maxY_, y);
        lastY_ = y;
        return Result<void>::Success();
    }

    // 점을 반올림하지도 합치지도 않고 앞 점과 잇는다.
    Result<void> AddExact(double x, float y) noexcept {
        auto added = hasLast_ ? Segment(currentX_, lastY_, x, y) : Result<void>::Success();
        currentX_ = x;
        minY_ = maxY_ = lastY_ = y;
        hasLast_ = true;
        return added;
    }

    // 열의 세로 줄(최대 → 최소)을 내보낸다(UE FlushConnectedLine).
    Result<void> Flush() noexcept {
        if (currentX_ >= 0 && minY_ != maxY_) {
            auto added = Point(currentX_, maxY_);
            if (added) {
                added = Point(currentX_, minY_);
            }

            return added;
        }

        return Result<void>::Success();
    }

private:
    void Reset() noexcept {
        currentX_ = -NumericLimits<double>::Max();
        minY_ = maxY_ = lastY_ = 0;
        hasLast_ = false;
        rightDone_ = false;
    }

    // (x0, y0) → (x1, y1)을 내보낸다. 화면 밖 끝은 여유 경계와의 교점으로 바꾼다.
    Result<void> Segment(double x0, float y0, double x1, float y1) noexcept {
        const double low = -static_cast<double>(ChartOffscreenMargin);
        const double high = width_ + static_cast<double>(ChartOffscreenMargin);
        const auto clip = [&](double& xa, float& ya, double xb, float yb, double edge) noexcept {
            if (xb != xa) {
                const double t = (edge - xa) / (xb - xa);
                ya = static_cast<float>(ya + (yb - ya) * t);
            }

            xa = edge;
        };
        if (x0 < low) {
            clip(x0, y0, x1, y1, low);
        }

        if (x1 > high) {
            clip(x1, y1, x0, y0, high);
        }

        auto added = Point(x0, y0);
        if (added) {
            added = Point(x1, y1);
        }

        return added;
    }

    // 같은 점이 이어지면 버린다(UE AddConnectedLinePoint).
    Result<void> Point(double x, float y) noexcept {
        const Vec2 point{static_cast<float>(x), y};
        const auto first = static_cast<usize>(out_.starts[out_.starts.Size() - 1]);
        if (out_.points.Size() > first && out_.points[out_.points.Size() - 1] == point) {
            return Result<void>::Success();
        }

        return out_.points.TryPushBack(point);
    }

    double width_;
    ChartPolyline& out_;
    double currentX_ = 0;
    float minY_ = 0;
    float maxY_ = 0;
    float lastY_ = 0;
    bool hasLast_ = false;
    bool rightDone_ = false;
};

} // namespace

float ChartPixelY(const ChartAxis& y, double value) noexcept {
    return static_cast<float>(math::Round(static_cast<double>(y.Size()) - y.ToPixel(value)));
}

namespace {

// 보이는 표본마다 add를 부른다. y NaN은 묶음을 끊는다.
template <class Add>
Result<void> BuildLine(Span<const ChartPoint> points, const ChartAxis& x, ChartPolyline& out,
                       const Add& add) noexcept {
    out.Clear();
    LineReducer reducer(x, out);
    auto reduced = reducer.Begin();
    usize begin = 0;
    usize end = 0;
    VisibleRange(points, x, begin, end);
    for (usize i = begin; reduced && i < end; ++i) {
        const ChartPoint& point = points[i];
        reduced = math::IsNaN(point.y) ? reducer.Break() : add(reducer, point);
    }

    if (reduced) {
        reduced = reducer.Flush();
    }

    // 마지막 빈 묶음은 뺀다.
    if (reduced && !out.starts.IsEmpty() &&
        out.starts[out.starts.Size() - 1] == static_cast<uint32>(out.points.Size())) {
        (void)out.starts.TryRemoveAt(out.starts.Size() - 1);
    }

    return reduced;
}

} // namespace

Result<void> ReduceLine(Span<const ChartPoint> points, const ChartAxis& x, const ChartAxis& y,
                        ChartPolyline& out) noexcept {
    return BuildLine(points, x, out, [&](LineReducer& line, const ChartPoint& point) noexcept {
        return line.Add(x.ToPixel(point.x), ChartPixelY(y, point.y));
    });
}

Result<void> PlaceLine(Span<const ChartPoint> points, const ChartAxis& x, const ChartAxis& y,
                       ChartPolyline& out) noexcept {
    return BuildLine(points, x, out, [&](LineReducer& line, const ChartPoint& point) noexcept {
        return line.AddExact(x.ToPixel(point.x), static_cast<float>(static_cast<double>(y.Size()) -
                                                                    y.ToPixel(point.y)));
    });
}

Result<void> ReduceSteps(Span<const ChartPoint> points, const ChartAxis& x, const ChartAxis& y,
                         ChartPolyline& out) noexcept {
    // 보이는 범위만 계단 점으로 펼친다(표본 i 앞에 (x_i, y_{i−1})).
    usize begin = 0;
    usize end = 0;
    VisibleRange(points, x, begin, end);
    Array<ChartPoint> steps(out.points.GetAllocator());
    auto reserved = steps.TryReserve((end - begin) * 2);
    if (!reserved) {
        return reserved;
    }

    for (usize i = begin; i < end; ++i) {
        if (i > begin && !math::IsNaN(points[i].y) && !math::IsNaN(points[i - 1].y)) {
            (void)steps.TryPushBack({points[i].x, points[i - 1].y});
        }

        (void)steps.TryPushBack(points[i]);
    }

    return ReduceLine(steps.View(), x, y, out);
}

Result<void> ReducePoints(Span<const ChartPoint> points, const ChartAxis& x, const ChartAxis& y,
                          Array<Vec2>& out) noexcept {
    out.Clear();
    const float height = y.Size();
    const auto buckets = static_cast<usize>(math::Ceil(height / ChartPointGrid)) + 1;
    struct Bucket {
        bool valid = false;
        Vec2 point{};
    };
    Array<Bucket> column(out.GetAllocator());
    auto sized = column.TryResize(buckets);
    if (!sized) {
        return sized;
    }

    const auto flush = [&]() noexcept -> Result<void> {
        for (Bucket& bucket : column) {
            if (bucket.valid) {
                bucket.valid = false;
                auto added = out.TryPushBack(bucket.point);
                if (!added) {
                    return added;
                }
            }
        }

        return Result<void>::Success();
    };
    usize begin = 0;
    usize end = 0;
    VisibleRange(points, x, begin, end);
    double currentX = -NumericLimits<double>::Max();
    const double half = static_cast<double>(ChartPointVisualSize) * 0.5;
    for (usize i = begin; i < end; ++i) {
        const ChartPoint& point = points[i];
        if (math::IsNaN(point.y)) {
            continue;
        }

        const double px = math::Round(x.ToPixel(point.x));
        if (px < -half || px >= static_cast<double>(x.Size()) + half) {
            continue;
        }

        // 전역(스크롤과 무관한) 격자 열에 맞춘다(UE AddPoint).
        const double aligned = math::Round(point.x * x.Scale() / ChartPointGrid) * ChartPointGrid;
        if (aligned > currentX + ChartPointGrid - 0.5) {
            auto flushed = flush();
            if (!flushed) {
                return flushed;
            }

            currentX = aligned;
        }

        const float py = ChartPixelY(y, point.y);
        const auto index = static_cast<int64>(math::Round(py / ChartPointGrid));
        if (index >= 0 && static_cast<usize>(index) < column.Size()) {
            column[static_cast<usize>(index)] = {true, {static_cast<float>(px), py}};
        }
    }

    return flush();
}

Result<void> ReduceBars(Span<const ChartPoint> points, double barWidth, double baseline,
                        const ChartAxis& x, const ChartAxis& y, Array<ChartBar>& out) noexcept {
    out.Clear();
    if (!math::IsFinite(barWidth) || barWidth < 0 || !math::IsFinite(baseline)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const double width = static_cast<double>(x.Size());
    const double margin = static_cast<double>(ChartOffscreenMargin);
    const float baselineY = ChartPixelY(y, baseline);
    usize begin = 0;
    usize end = 0;
    VisibleRange(points, x, begin, end);
    for (usize i = begin; i < end; ++i) {
        const ChartPoint& point = points[i];
        if (math::IsNaN(point.y)) {
            continue;
        }

        double x1 = math::Round(x.ToPixel(point.x));
        double x2 = math::Round(x.ToPixel(point.x + barWidth));
        if (x1 > width || x2 < 0) {
            continue;
        }

        x1 = math::Max(x1, -margin);
        x2 = math::Min(x2, width + margin);
        // 최소 폭 1 px다(UE AddBox).
        const auto w = static_cast<float>(x2 > x1 ? x2 - x1 : 1.0);
        const float py = ChartPixelY(y, point.y);
        // 1 px 막대는 같은 열·기준선 같은 쪽이면 더 먼 값으로 합친다.
        if (w == 1.0f && !out.IsEmpty()) {
            ChartBar& last = out[out.Size() - 1];
            if (last.width == 1.0f && last.x == static_cast<float>(x1) &&
                (last.y < baselineY) == (py < baselineY)) {
                last.y = last.y < baselineY ? math::Min(last.y, py) : math::Max(last.y, py);
                continue;
            }
        }

        auto added = out.TryPushBack({static_cast<float>(x1), w, py});
        if (!added) {
            return added;
        }
    }

    return Result<void>::Success();
}

Result<void> BuildAreaTriangles(const ChartPolyline& line, float baselineY,
                                Array<Vec2>& out) noexcept {
    out.Clear();
    for (usize batch = 0; batch < line.starts.Size(); ++batch) {
        const usize first = line.starts[batch];
        const usize last =
            batch + 1 < line.starts.Size() ? line.starts[batch + 1] : line.points.Size();
        for (usize i = first; i + 1 < last; ++i) {
            const Vec2 a = line.points[i];
            const Vec2 b = line.points[i + 1];
            if (b.x <= a.x) {
                continue;
            }

            // 사다리꼴 a·b·b'·a'(b'·a'는 기준선 위)를 삼각형 둘로 나눈다.
            const Vec2 triangles[] = {
                a, b, {b.x, baselineY}, a, {b.x, baselineY}, {a.x, baselineY}};
            auto added = out.TryAppend(Span<const Vec2>(triangles));
            if (!added) {
                return added;
            }
        }
    }

    return Result<void>::Success();
}

} // namespace rocks::ui
