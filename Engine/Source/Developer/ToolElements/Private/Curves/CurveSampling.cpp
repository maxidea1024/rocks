#include <Core/Math/MathUtility.h>
#include <ToolElements/Curves/CurveSampling.h>

namespace rocks::ui {

namespace {

// 구간이 직선인지 보는 자리다(UE InterpTimes — 가운데 대칭인 S자 곡선도 놓치지 않는다).
constexpr double CurveProbeAt[] = {0.25, 0.5, 0.6};
// 이보다 좁은 구간은 더 나누지 않는다.
constexpr double CurveProbePixels = 1.0;
// 직선과 이만큼 떨어지면 나눈다. UE의 1픽셀은 완만하게 굽은 자리에서 꺾인 선이 보인다.
constexpr double CurveStraightPixels = 0.25;
constexpr int32 CurveMaxRefineDepth = 12;

struct CurvePoint {
    double time = 0;
    double value = 0;
};

// 점을 픽셀로 바꿔 넣는다. 같은 픽셀 열에서는 처음·최소·최대·마지막만 남긴다.
class CurveColumnWriter {
public:
    CurveColumnWriter(const CurveSpace& space, Array<Vec2>& out) noexcept
        : space_(space), out_(out) {
    }

    Result<void> Add(CurvePoint point) noexcept {
        if (!math::IsFinite(point.value)) {
            return Result<void>::Success();
        }

        const Vec2 pixel = space_.ToPixel(point.time, point.value);
        const double column = math::Floor(static_cast<double>(pixel.x));
        if (count_ != 0 && column == column_) {
            low_ = pixel.y < low_.y ? pixel : low_;
            high_ = pixel.y > high_.y ? pixel : high_;
            last_ = pixel;
            ++count_;
            return Result<void>::Success();
        }

        if (auto flushed = Flush(); !flushed) {
            return flushed;
        }

        column_ = column;
        first_ = low_ = high_ = last_ = pixel;
        count_ = 1;
        return Result<void>::Success();
    }

    Result<void> Flush() noexcept {
        if (count_ == 0) {
            return Result<void>::Success();
        }

        count_ = 0;
        const bool lowFirst = low_.x <= high_.x;
        const Vec2 points[] = {first_, lowFirst ? low_ : high_, lowFirst ? high_ : low_, last_};
        for (const Vec2& point : points) {
            if (out_.Size() != 0 && out_[out_.Size() - 1] == point) {
                continue;
            }

            if (auto pushed = out_.TryPushBack(point); !pushed) {
                return pushed;
            }
        }

        return Result<void>::Success();
    }

    bool IsFull() const noexcept {
        return out_.Size() >= MaxCurveSamplePoints;
    }

private:
    const CurveSpace& space_;
    Array<Vec2>& out_;
    double column_ = 0;
    Vec2 first_{};
    Vec2 low_{};
    Vec2 high_{};
    Vec2 last_{};
    usize count_ = 0;
};

// from 뒤부터 to까지의 점을 넣는다(from은 이미 들어 있다).
Result<void> RefineCurve(const CurveSource& source, const CurveSpace& space, CurvePoint from,
                         CurvePoint to, int32 depth, CurveColumnWriter& writer) noexcept {
    const double span = to.time - from.time;
    if (span * space.PixelsPerTime() >= CurveProbePixels && depth < CurveMaxRefineDepth &&
        !writer.IsFull()) {
        const double tolerance = CurveStraightPixels / space.PixelsPerValue();
        CurvePoint probes[3];
        bool straight = true;
        for (usize index = 0; index < 3; ++index) {
            const double at = CurveProbeAt[index];
            probes[index].time = from.time + span * at;
            probes[index].value = source.Evaluate(probes[index].time);
            const double line = from.value + (to.value - from.value) * at;
            straight = straight && math::Abs(probes[index].value - line) <= tolerance;
        }

        if (!straight) {
            CurvePoint previous = from;
            for (const CurvePoint& probe : probes) {
                if (auto refined = RefineCurve(source, space, previous, probe, depth + 1, writer);
                    !refined) {
                    return refined;
                }

                previous = probe;
            }

            return RefineCurve(source, space, previous, to, depth + 1, writer);
        }
    }

    return writer.Add(to);
}

} // namespace

Result<void> SampleCurve(const CurveSource& source, Span<const CurveKeyView> keys,
                         const CurveSpace& space, Array<Vec2>& out) noexcept {
    out.Clear();
    if (!space.IsValid()) {
        return Result<void>::Success();
    }

    const double start = space.Time().min;
    const double end = space.Time().max;
    CurveColumnWriter writer(space, out);
    CurvePoint previous{start, source.Evaluate(start)};
    if (auto first = writer.Add(previous); !first) {
        return first;
    }

    // 화면 왼쪽 끝이 놓인 구간의 앞 키를 찾는다.
    usize next = 0;
    while (next < keys.Size() && keys[next].time <= start) {
        ++next;
    }

    const auto advance = [&](CurvePoint point) noexcept -> Result<void> {
        // 구간의 보간은 앞 키가 정한다. 첫 키 앞과 마지막 키 뒤는 외삽이라 값을 읽어 본다.
        const bool stepped =
            next != 0 && next < keys.Size() && keys[next - 1].shape.interp == CurveInterp::Constant;
        if (stepped) {
            if (auto held = writer.Add({point.time, previous.value}); !held) {
                return held;
            }

            return writer.Add(point);
        }

        return RefineCurve(source, space, previous, point, 0, writer);
    };
    for (; next < keys.Size() && keys[next].time < end; ++next) {
        const CurvePoint key{keys[next].time, keys[next].value};
        if (auto added = advance(key); !added) {
            return added;
        }

        previous = key;
    }

    if (auto last = advance({end, source.Evaluate(end)}); !last) {
        return last;
    }

    return writer.Flush();
}

} // namespace rocks::ui
