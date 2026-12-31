#include <Core/Math/MathUtility.h>
#include <MotionWarping/MotionWarpThreshold.h>

// 목표의 규칙이 재고 견주는 계산이다(Docs/Design/MotionWarping 2.4절).
namespace rocks {

namespace motion_warp_threshold {

constexpr double FullAngle = 180.0;
// 재는 자리가 이보다 가까우면 방향을 정할 수 없다(cm).
constexpr double MinDirectionDistance = 1.0;
// 앞 방향에서 위의 성분을 뺀 길이가 이보다 짧으면 바로 위나 아래를 보는 것이다.
constexpr double MinForwardLength = 1.0e-4;

bool IsAngle(MotionWarpMeasure measure) noexcept {
    return measure == MotionWarpMeasure::Angle || measure == MotionWarpMeasure::HorizontalAngle;
}

Vec3d WithoutHeight(const Vec3d& vector, const Vec3d& up) noexcept {
    return vector - up * Dot(vector, up);
}

Optional<double> AngleBetween(const Vec3d& forward, const Vec3d& toward) noexcept {
    if (forward.Length() < MinForwardLength || toward.Length() < MinDirectionDistance) {
        return {};
    }

    return math::RadiansToDegrees(
        math::Atan2(Cross(forward, toward).Length(), Dot(forward, toward)));
}

} // namespace motion_warp_threshold

bool IsUsableMotionWarpThreshold(const MotionWarpThreshold& threshold) noexcept {
    using namespace motion_warp_threshold;
    const double value = threshold.value;
    const double margin = threshold.margin;
    if (!math::IsFinite(value) || !math::IsFinite(margin) || value < 0.0 || margin < 0.0) {
        return false;
    }

    if (IsAngle(threshold.measure) && value > FullAngle) {
        return false;
    }

    if (margin == 0.0) {
        return true;
    }

    // 맞은 뒤에 풀리는 값이 잴 수 있는 범위 안에 있어야 한다.
    return threshold.comparison == MotionWarpComparison::Greater
               ? margin < value
               : !IsAngle(threshold.measure) || value + margin < FullAngle;
}

Optional<double> MeasureMotionWarp(MotionWarpMeasure measure, const MotionWarpViewpoint& from,
                                   const Vec3d& to) noexcept {
    using namespace motion_warp_threshold;
    const Vec3d toward = to - from.location;
    switch (measure) {
    case MotionWarpMeasure::Distance:
        return toward.Length();
    case MotionWarpMeasure::HorizontalDistance:
        return WithoutHeight(toward, from.up).Length();
    case MotionWarpMeasure::Height:
        return math::Abs(Dot(toward, from.up));
    case MotionWarpMeasure::Angle:
        return AngleBetween(from.forward, toward);
    case MotionWarpMeasure::HorizontalAngle:
        return AngleBetween(WithoutHeight(from.forward, from.up), WithoutHeight(toward, from.up));
    }

    return {};
}

bool MeetsMotionWarpThreshold(const MotionWarpThreshold& threshold, const MotionWarpViewpoint& from,
                              const Vec3d& to, bool wasMet) noexcept {
    const Optional<double> measured = MeasureMotionWarp(threshold.measure, from, to);
    if (!measured) {
        return false;
    }

    const double margin = wasMet ? threshold.margin : 0.0;
    return threshold.comparison == MotionWarpComparison::Greater
               ? *measured > threshold.value - margin
               : *measured < threshold.value + margin;
}

} // namespace rocks
