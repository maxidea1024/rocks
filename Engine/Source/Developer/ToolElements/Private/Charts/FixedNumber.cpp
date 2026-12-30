#include "FixedNumber.h"
#include "PowerOfTen.h"

#include <Core/Math/MathUtility.h>

namespace rocks::ui {

namespace {

constexpr double Ten = 10.0;
// 고정 소수로 쓸 수 있는 최대 정수부(uint64 안 — 넘으면 지수 표기)다.
constexpr double MaxFixedMagnitude = 9.0e18;
// 지수 표기 가수 소수 자리(유효 숫자 3자리)다.
constexpr int32 ScientificMantissaDecimals = 2;

Result<void> AppendChar(String& out, char c) noexcept {
    return out.TryAppend(StringView(&c, 1));
}

} // namespace

Result<void> AppendScientific(String& out, double value) noexcept {
    if (!math::IsFinite(value)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (value == 0) {
        return AppendFixed(out, 0, ScientificMantissaDecimals);
    }

    const double power = PowerOfTenAtMost(math::Abs(value));
    int32 exponent = 0;
    for (double p = power; p >= Ten; p /= Ten) {
        ++exponent;
    }

    for (double p = power; p < 1; p *= Ten) {
        --exponent;
    }

    double mantissa = value / power;
    // 반올림으로 가수가 10이 되면 지수를 올린다(9.996e3 → 1.00e+4).
    double rounding = 1;
    for (int32 i = 0; i < ScientificMantissaDecimals; ++i) {
        rounding *= Ten;
    }

    if (math::Round(math::Abs(mantissa) * rounding) >= Ten * rounding) {
        mantissa /= Ten;
        ++exponent;
    }

    auto written = AppendFixed(out, mantissa, ScientificMantissaDecimals);
    if (written) {
        written = out.TryAppend(exponent < 0 ? "e-" : "e+");
    }

    if (written) {
        written = AppendFixed(out, exponent < 0 ? -exponent : exponent, 0);
    }

    return written;
}

Result<void> AppendFixed(String& out, double value, int32 decimals) noexcept {
    decimals = decimals < 0 ? 0 : (decimals > MaxFixedDecimals ? MaxFixedDecimals : decimals);
    double scale = 1;
    for (int32 i = 0; i < decimals; ++i) {
        scale *= Ten;
    }

    if (!math::IsFinite(value)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const bool negative = value < 0;
    const double magnitude = math::Round(math::Abs(value) * scale);
    if (!math::IsFinite(magnitude) || magnitude > MaxFixedMagnitude) {
        return AppendScientific(out, value);
    }

    const auto scaled = static_cast<uint64>(magnitude);
    const auto divisor = static_cast<uint64>(scale);
    const uint64 whole = scaled / divisor;
    uint64 fraction = scaled % divisor;
    char digits[32];
    usize count = 0;
    uint64 rest = whole;
    do {
        digits[count++] = static_cast<char>('0' + rest % 10);
        rest /= 10;
    } while (rest != 0);

    auto written = negative && scaled != 0 ? AppendChar(out, '-') : Result<void>::Success();
    while (written && count > 0) {
        written = AppendChar(out, digits[--count]);
    }

    if (written && decimals > 0) {
        written = AppendChar(out, '.');
        char fractionDigits[MaxFixedDecimals];
        for (int32 i = decimals - 1; i >= 0; --i) {
            fractionDigits[i] = static_cast<char>('0' + fraction % 10);
            fraction /= 10;
        }

        for (int32 i = 0; written && i < decimals; ++i) {
            written = AppendChar(out, fractionDigits[i]);
        }
    }

    return written;
}

} // namespace rocks::ui
