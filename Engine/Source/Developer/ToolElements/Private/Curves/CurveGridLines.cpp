#include "../Charts/PowerOfTen.h"

#include <Core/Math/MathUtility.h>
#include <ToolElements/Curves/CurveGridLines.h>

namespace rocks::ui {

namespace {

// 보이는 범위에 비해 선이 이보다 많아질 입력은 그리지 않는다(글자보다 촘촘한 격자).
constexpr double CurveGridMaximumLines = 4096;

// 어림한 간격에 가까운 큰 선 간격이다.
double CurveGridStep(double rough) noexcept {
    const double order = PowerOfTenAtMost(rough);
    const double scale = math::Round(rough / order);
    const double base = math::Abs(scale - 5.0) < math::Abs(scale - 2.0) ? 5.0 : 2.0;
    double factor = 1;
    while (factor * base <= scale) {
        factor *= base;
    }

    return factor * order;
}

} // namespace

Result<double> BuildCurveGridLines(const Interval<double>& range, double pixels, double spacing,
                                   Array<CurveGridLine>& out) noexcept {
    out.Clear();
    if (!range.IsValid() || range.Size() <= 0 || !(pixels > 0) || !(spacing > 0)) {
        return Result<double>::Success(0);
    }

    const double step = CurveGridStep(range.Size() * (spacing / pixels));
    const double minor = step / CurveGridMinorDivisions;
    const double first = math::Ceil(range.min / minor);
    const double last = math::Floor(range.max / minor);
    // 2^53을 넘는 번호는 1을 더해도 바뀌지 않아 셀 수 없다.
    if (!(minor > 0) || !(last - first < CurveGridMaximumLines) ||
        !(math::Max(math::Abs(first), math::Abs(last)) < 9007199254740992.0)) {
        return Result<double>::Success(0);
    }

    // 간격을 거듭 더하지 않고 번호에 곱한다(0과 큰 선이 정확한 값에 놓인다).
    for (double index = first; index <= last; ++index) {
        const bool major = math::Fmod(index, static_cast<double>(CurveGridMinorDivisions)) == 0;
        const double value = major ? index / CurveGridMinorDivisions * step : index * minor;
        if (auto added = out.TryPushBack({value, major}); !added) {
            return Result<double>::Failure(added.Error());
        }
    }

    return Result<double>::Success(step);
}

} // namespace rocks::ui
