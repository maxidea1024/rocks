#include "FixedNumber.h"
#include "PowerOfTen.h"

#include <Core/Math/MathUtility.h>
#include <ToolElements/Charts/ChartTicks.h>

namespace rocks::ui {

namespace {

// 좋은 수 배수다.
constexpr double NiceMultipliers[] = {1, 2, 5, 10};
// 소수 자리 상한이다(ns 아래로는 쓰지 않는다).
constexpr int32 MaxDecimals = MaxFixedDecimals;
constexpr double Ten = 10.0;
// 눈금 수 상한이다(배율이 커도 보이는 크기 / 간격이라 넘지 않지만 무한 반복을 막는다).
constexpr usize MaxTicks = 1u << 16;
// 값 글자를 지수 표기로 바꾸는 크기 경계다(이보다 크거나, 0이 아니면서 작으면 "1.23e+15").
constexpr double ScientificLargeMagnitude = 1.0e15;
constexpr double ScientificSmallMagnitude = 1.0e-6;

struct TimeUnit {
    double scale;
    const char* suffix;
};

// UE TimeUtils 단위 순서다.
constexpr TimeUnit TimeUnits[] = {
    {1.0, " s"}, {1.0e-3, " ms"}, {1.0e-6, " \xC2\xB5s"}, {1.0e-9, " ns"}};

// step을 보이는 데 필요한 소수 자리다.
int32 DecimalsFor(double step) noexcept {
    int32 decimals = 0;
    double scaled = step;
    while (decimals < MaxDecimals && math::Abs(scaled - math::Round(scaled)) > 1.0e-6 * scaled) {
        scaled *= Ten;
        ++decimals;
    }

    return decimals;
}

} // namespace

Result<void> TimeTicks(const ChartAxis& axis, Array<ChartTick>& out) noexcept {
    out.Clear();
    const double size = static_cast<double>(axis.Size());
    if (size <= 0) {
        return Result<void>::Success();
    }

    // UE: VX = StartTime × ScaleX, 전역 격자에 맞춘 첫 눈금 오프셋(반올림)이다.
    const double vx = axis.Start() * axis.Scale();
    const double minorN = math::Floor(vx / ChartTimeMinorSpacing);
    const double majorN = math::Floor(vx / ChartTimeMajorSpacing);
    const auto minorOffset = static_cast<float>(math::Round(minorN * ChartTimeMinorSpacing - vx));
    const auto majorOffset = static_cast<float>(math::Round(majorN * ChartTimeMajorSpacing - vx));
    for (float x = minorOffset; x < axis.Size() && out.Size() < MaxTicks;
         x += ChartTimeMinorSpacing) {
        // UE: 큰 눈금에서 짝수 번째 작은 눈금은 높이 5, 홀수는 4다.
        const bool tenth =
            static_cast<int32>((x - majorOffset) / ChartTimeMinorSpacing + 0.4f) % 2 == 0;
        auto added = out.TryPushBack(
            {axis.FromPixel(x), x, tenth ? ChartTimeMinorHeight : ChartTimeMinorHeight - 1, false});
        if (!added) {
            return added;
        }
    }

    for (float x = majorOffset; x < axis.Size() + ChartTimeMajorSpacing && out.Size() < MaxTicks;
         x += ChartTimeMajorSpacing) {
        auto added = out.TryPushBack({axis.FromPixel(x), x, ChartTimeMajorHeight, true});
        if (!added) {
            return added;
        }
    }

    return Result<void>::Success();
}

double TimeTickPrecision(const ChartAxis& axis) noexcept {
    const double majorDuration = ChartTimeMajorSpacing / axis.Scale();
    return math::Max(majorDuration / Ten, ChartTimeMinPrecision);
}

Result<double> NiceTicks(const ChartAxis& axis, Array<ChartTick>& out, float minSpacing) noexcept {
    out.Clear();
    if (axis.Size() <= 0 || axis.Scale() <= 0 || !math::IsFinite(minSpacing) || minSpacing <= 0) {
        return Result<double>::Success(0.0);
    }

    const double raw = static_cast<double>(minSpacing) / axis.Scale();
    const double power = PowerOfTenAtMost(raw);
    double step = power * Ten;
    for (double multiplier : NiceMultipliers) {
        if (power * multiplier >= raw) {
            step = power * multiplier;
            break;
        }
    }

    const double first = math::Ceil(axis.Start() / step) * step;
    const double end = axis.End();
    for (usize i = 0; out.Size() < MaxTicks; ++i) {
        const double value = first + step * static_cast<double>(i);
        if (value > end) {
            break;
        }

        auto added = out.TryPushBack({value, static_cast<float>(axis.ToPixel(value)), 0.0f, true});
        if (!added) {
            return Result<double>::Failure(added.Error());
        }
    }

    return Result<double>::Success(step);
}

Result<void> FormatChartTime(double seconds, double precision, String& out) noexcept {
    if (!math::IsFinite(seconds) || !math::IsFinite(precision) || precision <= 0) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // 단위는 값의 크기(0이면 정밀도)로 고르고, 소수 자리는 그 단위에서 정밀도를 보일 만큼이다.
    const double magnitude = seconds != 0 ? math::Abs(seconds) : precision;
    const TimeUnit* unit = &TimeUnits[0];
    for (const TimeUnit& candidate : TimeUnits) {
        unit = &candidate;
        if (magnitude >= candidate.scale) {
            break;
        }
    }

    const double inUnit = precision / unit->scale;
    int32 decimals = 0;
    for (double place = 1; place > inUnit * (1 + 1e-9) && decimals < MaxDecimals; place /= Ten) {
        ++decimals;
    }

    auto written = AppendFixed(out, seconds / unit->scale, decimals);
    if (written) {
        written = out.TryAppend(unit->suffix);
    }

    return written;
}

Result<void> FormatChartValue(double value, double step, bool siPrefix, String& out) noexcept {
    if (!math::IsFinite(value)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    struct Prefix {
        double scale;
        const char* suffix;
    };
    constexpr Prefix Prefixes[] = {{1.0e9, " G"}, {1.0e6, " M"}, {1.0e3, " k"}};
    double shown = value;
    double shownStep = step;
    const char* suffix = "";
    if (siPrefix) {
        for (const Prefix& prefix : Prefixes) {
            if (math::Abs(value) >= prefix.scale) {
                shown = value / prefix.scale;
                shownStep = step / prefix.scale;
                suffix = prefix.suffix;
                break;
            }
        }
    }

    // 아주 크거나 작은 값은 지수 표기다.
    const double absolute = math::Abs(shown);
    if (absolute >= ScientificLargeMagnitude ||
        (absolute != 0 && absolute < ScientificSmallMagnitude)) {
        auto written = AppendScientific(out, shown);
        if (written) {
            written = out.TryAppend(suffix);
        }

        return written;
    }

    // 유효 숫자 3자리(소수 자리 = max(0, 2 − ⌊log₁₀|x|⌋) — 정수부가 길면 소수 없음)와 간격을 보일
    // 자리 중 큰 쪽이다.
    int32 decimals = 0;
    if (shown != 0) {
        int32 exponent = 0;
        for (double power = PowerOfTenAtMost(math::Abs(shown)); power >= Ten; power /= Ten) {
            ++exponent;
        }

        for (double power = PowerOfTenAtMost(math::Abs(shown)); power < 1; power *= Ten) {
            --exponent;
        }

        const int32 significant = ChartValueSignificantDigits - 1 - exponent;
        decimals = significant > 0 ? significant : 0;
    }

    if (shownStep > 0) {
        const int32 stepDecimals = DecimalsFor(shownStep);
        decimals = stepDecimals > decimals ? stepDecimals : decimals;
    }

    auto written = AppendFixed(out, shown, decimals);
    if (written) {
        written = out.TryAppend(suffix);
    }

    return written;
}

} // namespace rocks::ui
