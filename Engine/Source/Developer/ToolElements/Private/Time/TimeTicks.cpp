#include "../Charts/PowerOfTen.h"

#include <Base/InitializerList.h>
#include <Core/Math/MathUtility.h>
#include <ToolElements/Time/TimeTicks.h>

namespace rocks::ui {

namespace {

constexpr double SecondsPerMinute = 60;
constexpr double SecondsPerHour = 3600;
constexpr double SmallestInterval = 1.0e-9;
constexpr double DecimalSteps[] = {1, 2, 5};
constexpr double ClockSteps[] = {1, 2, 5, 10, 30};
// 이보다 눈금이 많아질 입력은 그리지 않는다.
constexpr double MaximumTicks = 4096;
// 간격이 다른 간격의 정수 배인지 보는 여유다.
constexpr double DivisionTolerance = 1.0e-6;

// 작은 것부터 늘어놓은 간격 후보다. 큰 눈금을 찾으면 더 담지 않는다.
class IntervalList {
public:
    explicit IntervalList(double wanted) noexcept : wanted_(wanted) {
    }

    // 큰 눈금을 찾았으면(또는 자리가 없으면) 참이다.
    bool Add(double interval) noexcept {
        if (!Done()) {
            items_[count_++] = interval;
        }

        return Done();
    }

    bool Done() const noexcept {
        return count_ == Capacity || (count_ > 0 && items_[count_ - 1] >= wanted_);
    }

    TimeTickStep Pick(double smallest) const noexcept {
        const double major = items_[count_ - 1];
        for (usize i = 0; i + 1 < count_; ++i) {
            const double divisions = math::Round(major / items_[i]);
            if (items_[i] >= smallest &&
                math::Abs(major / items_[i] - divisions) <= DivisionTolerance * divisions) {
                return {major, static_cast<int32>(divisions)};
            }
        }

        return {major, 1};
    }

private:
    static constexpr usize Capacity = 128;

    double wanted_;
    double items_[Capacity];
    usize count_ = 0;
};

// unit × (1·2·5 × 10ⁿ)를 first 근처부터 end 앞까지 담는다.
void AddDecimalSteps(IntervalList& list, double unit, double first, double end) noexcept {
    for (double order =
             math::Max(PowerOfTenAtMost(math::Max(first, SmallestInterval)), SmallestInterval);
         order < end && !list.Done(); order *= 10) {
        for (const double step : DecimalSteps) {
            if (order * step < end) {
                (void)list.Add(unit * (order * step));
            }
        }
    }
}

// 1초를 이루는 프레임 수의 약수를 작은 것부터 담는다. 2·3·5로 거듭 나눈다(UE).
void AddFrameSteps(IntervalList& list, double interval, int32 perSecond) noexcept {
    int32 divisors[32];
    usize count = 0;
    for (int32 rest = perSecond; rest > 1;) {
        rest = rest % 2 == 0 ? rest / 2 : rest % 3 == 0 ? rest / 3 : rest % 5 == 0 ? rest / 5 : 1;
        divisors[count++] = rest;
    }

    while (count > 0) {
        (void)list.Add(interval * divisors[--count]);
    }
}

// 1을 더하면 값이 바뀌는 번호인지다. 넘으면 눈금을 셀 수 없다.
bool CanCount(double index) noexcept {
    return math::Abs(index) < 9007199254740992.0;
}

} // namespace

TimeTickStep FindTimeTickStep(const TimeFormat& format, double pixelsPerSecond,
                              double labelPixels) noexcept {
    if (!format.IsValid() || !math::IsFinite(pixelsPerSecond) || pixelsPerSecond <= 0 ||
        !math::IsFinite(labelPixels) || labelPixels < 0) {
        return {};
    }

    const double smallest = (labelPixels + TimeTickMinorGap) / pixelsPerSecond;
    // 글자가 없어도(너비 0) 큰 눈금은 작은 눈금보다 촘촘하지 않다.
    const double wanted = math::Max(labelPixels * TimeTickMajorSpread / pixelsPerSecond, smallest);
    constexpr double endless = NumericLimits<double>::Max();
    IntervalList list(wanted);
    double second = 1;
    if (!format.rate) {
        AddDecimalSteps(list, 1, smallest, 1);
    } else if (format.rate->AsDecimal() >= 1) {
        const double fps = math::Round(format.rate->AsDecimal());
        const double interval = format.rate->AsInterval();
        AddFrameSteps(list, interval, static_cast<int32>(fps));
        second = format.display == TimeDisplay::Seconds || format.display == TimeDisplay::Number
                     ? 1
                     : fps * interval;
    } else {
        // 한 프레임이 1초보다 길다. 프레임 수로만 센다.
        AddDecimalSteps(list, format.rate->AsInterval(), 1, endless);
    }

    for (const double unit : {second, second * SecondsPerMinute}) {
        for (const double step : ClockSteps) {
            (void)list.Add(unit * step);
        }
    }

    AddDecimalSteps(list, second * SecondsPerHour, 1, endless);
    return list.Pick(smallest);
}

Result<void> BuildTimeTicks(const Interval<double>& range, const TimeTickStep& step,
                            Array<TimeTick>& out) noexcept {
    out.Clear();
    if (!range.IsValid() || !(step.major > 0) || step.divisions < 1) {
        return Result<void>::Success();
    }

    const double divisions = step.divisions;
    const double first = math::Floor(range.min / step.major) * divisions;
    const double last = math::Floor(range.max / step.major * divisions);
    if (!(last - first < MaximumTicks) || !CanCount(first) || !CanCount(last)) {
        return Result<void>::Success();
    }

    // 간격을 거듭 더하지 않고 번호에 곱한다(오차가 쌓이지 않고 0이 정확하다).
    for (double index = first; index <= last; ++index) {
        const double part = index - math::Floor(index / divisions) * divisions;
        if (auto added = out.TryPushBack(
                {index / divisions * step.major, part == 0, part > 0 && part * 2 == divisions});
            !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

} // namespace rocks::ui
