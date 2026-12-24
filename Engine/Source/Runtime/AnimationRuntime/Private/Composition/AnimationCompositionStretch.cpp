#include <Animation/Composition/AnimationCompositionValidation.h>
#include <AnimationRuntime/Composition/AnimationCompositionStretch.h>
#include <Base/NumericLimits.h>
#include <Core/Assert.h>
#include <Core/Math/MathUtility.h>
#include <Curves/TangentCurve.h>

// 시간 늘이기다(Docs/Design/AnimationComposition 5.5절).
namespace rocks {

namespace animation_composition_stretch {

// 커브를 재는 간격과, 합칠 만큼 비슷한 값의 차이다(UE SamplingRate와 CurveValueMinPrecision의
// 기본값).
constexpr double SamplesPerSecond = 60.0;
constexpr float SimilarStrength = 0.01f;
// 커브의 가장 큰 값이 이보다 작으면 쓰지 않는다(UE UE_KINDA_SMALL_NUMBER).
constexpr float MinPeak = 1.0e-4f;

// strength가 1인 구간의 빠르기는 0인 구간의 1 + gain배다(UE S_Min, S_Max).
constexpr double MinGain = -0.99;
constexpr double MaxGain = 100.0;

// gain 하나로 재생했을 때 걸리는 시간을 원래 시간으로 나눈 값과 그 기울기다. gain이 커지면 준다.
struct Share {
    double value = 0.0;
    double slope = 0.0;
};

double EndOf(Span<const AnimationCompositionStretchMarker> markers, usize index,
             double length) noexcept {
    return index + 1 < markers.Size() ? markers[index + 1].position : length;
}

Share ShareAt(Span<const AnimationCompositionStretchMarker> markers, double length,
              double gain) noexcept {
    Share share;
    for (usize index = 0; index < markers.Size(); ++index) {
        const double part = (EndOf(markers, index, length) - markers[index].position) / length;
        const double strength = static_cast<double>(markers[index].strength);
        const double speed = 1.0 + gain * strength;
        share.value += part / speed;
        share.slope -= part * strength / (speed * speed);
    }

    return share;
}

// 전체 시간이 원래의 wanted배가 되는 gain이다. 한계를 넘으면 한계다. 넘은 몫은 모든 구간이 함께
// 나눈다.
double FindGain(Span<const AnimationCompositionStretchMarker> markers, double length,
                double wanted) noexcept {
    // 뉴턴법은 몇 번이면 끝난다. 반올림 때문에 제자리를 돌아도 멈춘다.
    constexpr uint32 MaxSteps = 64;
    constexpr double Precision = 1.0e-13;
    if (ShareAt(markers, length, MaxGain).value >= wanted) {
        return MaxGain;
    }

    if (ShareAt(markers, length, MinGain).value <= wanted) {
        return MinGain;
    }

    double low = MinGain;
    double high = MaxGain;
    double gain = 0.0;
    for (uint32 step = 0; step < MaxSteps; ++step) {
        const Share share = ShareAt(markers, length, gain);
        if (share.value > wanted) {
            low = gain;
        } else {
            high = gain;
        }

        double next = gain - (share.value - wanted) / share.slope;
        // 비교 방향 덕분에 NaN도 걸린다.
        if (!(next >= low && next <= high)) {
            next = (low + high) * 0.5;
        }

        const double moved = math::Abs(next - gain);
        gain = next;
        if (moved <= Precision * (1.0 + math::Abs(gain))) {
            break;
        }
    }

    return gain;
}

} // namespace animation_composition_stretch

Result<void>
BakeAnimationCompositionStretch(const TangentCurve& curve, float length,
                                Array<AnimationCompositionStretchMarker>& out) noexcept {
    using namespace animation_composition_stretch;
    out.Clear();
    if (!math::IsFinite(length) || !(length > 0.0f)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const double exactLength = static_cast<double>(length);
    // float로 줄어든 길이가 표본 하나를 잃지 않게 조금 넘는 것을 받는다.
    const double counted =
        math::Floor((exactLength + AnimationCompositionTimeTolerance) * SamplesPerSecond);
    if (counted > static_cast<double>(NumericLimits<uint32>::Max())) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const uint32 count = math::Max(static_cast<uint32>(counted), 1u);
    const auto positionAt = [&](uint32 index) noexcept {
        return exactLength * static_cast<double>(index) / static_cast<double>(count);
    };
    const auto valueAt = [&](uint32 index) noexcept {
        // 표본 시간이 반올림 때문에 같은 시간의 키보다 앞서지 않게 조금 뒤를 읽는다.
        const double time = positionAt(index) + AnimationCompositionTimeTolerance;
        const float value = curve.Evaluate(math::Min(static_cast<float>(time), length));
        // 비교 방향 덕분에 NaN은 0이다.
        return value > 0.0f ? math::Min(value, NumericLimits<float>::Max()) : 0.0f;
    };

    float peak = 0.0f;
    for (uint32 index = 0; index < count; ++index) {
        peak = math::Max(peak, valueAt(index));
    }

    if (peak < MinPeak) {
        return Result<void>::Success();
    }

    for (uint32 index = 0; index < count; ++index) {
        AnimationCompositionStretchMarker marker;
        marker.position = positionAt(index);
        marker.strength = valueAt(index) / peak;
        if (!out.IsEmpty() && math::Abs(out.Last().strength - marker.strength) <= SimilarStrength) {
            continue;
        }

        if (auto added = out.TryPushBack(marker); !added) {
            return added;
        }
    }

    // 구간이 하나면 배율대로 고르게 재생하는 것과 같다.
    if (out.Size() < 2) {
        out.Clear();
    }

    return Result<void>::Success();
}

Result<void>
AnimationCompositionStretch::Update(Span<const AnimationCompositionStretchMarker> markers,
                                    float length, float rate) noexcept {
    using namespace animation_composition_stretch;
    ROCKS_ASSERT(math::IsFinite(rate) && math::IsFinite(length));
    if (markers.Size() < 2) {
        knots_.Clear();
        return Result<void>::Success();
    }

    // 배율이 1이어도 자리를 잡아, 재생 중에 배율을 바꿀 때 실패하지 않게 한다.
    if (auto reserved = knots_.TryReserve(markers.Size() + 1); !reserved) {
        return reserved;
    }

    knots_.Clear();
    const double speed = math::Abs(static_cast<double>(rate));
    if (speed == 0.0 || speed == 1.0) {
        return Result<void>::Success();
    }

    const double exactLength = static_cast<double>(length);
    const double gain = FindGain(markers, exactLength, 1.0 / speed);
    // 전체를 이 값으로 나누면 고른 위치의 끝이 길이가 된다. gain이 한계에 걸렸을 때 남은 몫을 모든
    // 구간에 같은 비율로 나누는 일도 이것이 한다.
    const double total = ShareAt(markers, exactLength, gain).value;
    double even = 0.0;
    for (usize index = 0; index < markers.Size(); ++index) {
        Knot knot;
        knot.position = markers[index].position;
        knot.even = math::Min(even, exactLength);
        (void)knots_.TryPushBack(knot);
        const double part = EndOf(markers, index, exactLength) - knot.position;
        even += part / ((1.0 + gain * static_cast<double>(markers[index].strength)) * total);
    }

    Knot last;
    last.position = exactLength;
    last.even = exactLength;
    (void)knots_.TryPushBack(last);
    return Result<void>::Success();
}

double AnimationCompositionStretch::ToEven(double position) const noexcept {
    return Map(position, &Knot::position, &Knot::even);
}

double AnimationCompositionStretch::ToPosition(double even) const noexcept {
    return Map(even, &Knot::even, &Knot::position);
}

double AnimationCompositionStretch::Map(double value, double Knot::* from,
                                        double Knot::* to) const noexcept {
    if (knots_.IsEmpty()) {
        return value;
    }

    // value 이하에서 시작하는 마지막 구간을 찾는다.
    usize low = 0;
    usize high = knots_.Size() - 1;
    while (high - low > 1) {
        const usize middle = low + (high - low) / 2;
        if (knots_[middle].*from <= value) {
            low = middle;
        } else {
            high = middle;
        }
    }

    const Knot& begin = knots_[low];
    const Knot& end = knots_[high];
    const double width = end.*from - begin.*from;
    const double ratio = width > 0.0 ? (value - begin.*from) / width : 0.0;
    // 구간을 넘지 않게 하면 반올림이 있어도 구간 사이의 순서가 바뀌지 않는다.
    if (ratio >= 1.0) {
        return end.*to;
    }

    return math::Clamp(begin.*to + ratio * (end.*to - begin.*to), begin.*to, end.*to);
}

} // namespace rocks
