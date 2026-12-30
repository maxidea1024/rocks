#include "../Charts/FixedNumber.h"

#include <Core/Math/MathUtility.h>
#include <ToolElements/Editing/ViewRange.h>
#include <ToolElements/Time/TimeFormat.h>

namespace rocks::ui {

namespace {

// 프레임 경계에 이만큼(프레임) 가까우면 그 프레임이다. 초로 바꿨다 돌아온 오차를 흡수한다.
constexpr double FrameTolerance = 1.0e-3;
// Seconds 글자가 resolution과 어긋나도 되는 비율이다.
constexpr double DecimalTolerance = 0.01;
constexpr double SecondsPerMinute = 60;
constexpr double MinutesPerHour = 60;
constexpr int32 TimecodeDigits = 2;

// resolution만큼 떨어진 두 시간이 다르게 보이는 소수 자리다.
int32 DecimalsFor(double resolution) noexcept {
    int32 decimals = 0;
    double scaled = resolution;
    while (decimals < MaxFixedDecimals &&
           math::Abs(scaled - math::Round(scaled)) > DecimalTolerance * scaled) {
        scaled *= 10;
        ++decimals;
    }

    return decimals;
}

int32 DigitsOf(double whole) noexcept {
    int32 digits = 1;
    for (; whole >= 10; whole /= 10) {
        ++digits;
    }

    return digits;
}

// whole을 적어도 digits자리로 쓴다(앞은 0).
Result<void> AppendPadded(String& out, double whole, int32 digits) noexcept {
    for (int32 i = DigitsOf(whole); i < digits; ++i) {
        if (auto padded = out.TryAppend("0"); !padded) {
            return padded;
        }
    }

    return AppendFixed(out, whole, 0);
}

Result<void> AppendTimecode(String& out, double frame, FrameRate rate) noexcept {
    // 1초를 채우는 프레임 수는 반올림한 값이다(29.97은 30).
    const double perSecond = math::Max(math::Round(rate.AsDecimal()), 1.0);
    double rest = math::Abs(frame);
    const double frames = math::Fmod(rest, perSecond);
    rest = math::Floor(rest / perSecond);
    const double seconds = math::Fmod(rest, SecondsPerMinute);
    rest = math::Floor(rest / SecondsPerMinute);
    const double minutes = math::Fmod(rest, MinutesPerHour);
    const double hours = math::Floor(rest / MinutesPerHour);

    auto written = frame < 0 ? out.TryAppend("-") : Result<void>::Success();
    const double parts[] = {hours, minutes, seconds};
    for (const double part : parts) {
        if (written) {
            written = AppendPadded(out, part, TimecodeDigits);
        }

        if (written) {
            written = out.TryAppend(":");
        }
    }

    return written ? AppendPadded(out, frames, math::Max(TimecodeDigits, DigitsOf(perSecond - 1)))
                   : Move(written);
}

} // namespace

double TimeFormat::FrameAt(double seconds) const noexcept {
    if (!rate) {
        return 0;
    }

    const double frame = seconds * rate->AsDecimal();
    const double nearest = math::Round(frame);
    return math::Abs(frame - nearest) <= FrameTolerance ? nearest : math::Floor(frame);
}

double TimeFormat::SnapToFrame(double seconds) const noexcept {
    return rate ? math::Round(seconds * rate->AsDecimal()) * rate->Denominator() / rate->Numerator()
                : seconds;
}

double TimeFormat::ShortestStep() const noexcept {
    return rate ? rate->AsInterval() : ViewRangeMinimumSpan;
}

Result<void> FormatTime(const TimeFormat& format, double seconds, double resolution,
                        String& out) noexcept {
    if (!format.IsValid() || !math::IsFinite(seconds) || !(resolution > 0)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    switch (format.display) {
    case TimeDisplay::Frames:
        return AppendFixed(out, format.FrameAt(seconds), 0);
    case TimeDisplay::Timecode:
        return AppendTimecode(out, format.FrameAt(seconds), *format.rate);
    case TimeDisplay::Seconds:
    case TimeDisplay::Number:
        break;
    }

    auto written = AppendFixed(out, seconds, DecimalsFor(resolution));
    return written && format.display == TimeDisplay::Seconds ? out.TryAppend("s") : Move(written);
}

} // namespace rocks::ui
