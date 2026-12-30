#include "RigSplinePath.h"

#include "RigElementAccess.h"
#include "RigNumbers.h"
#include "RigSpatialMath.h"

#include <Core/Math/MathUtility.h>

namespace rocks::rig_nodes {

bool RigSplinePath::Measure(RigNodeContext& context) noexcept {
    // 표본이 하나여도 자리를 본다.
    bool isFinite = samples[0].translation.IsFinite();
    distances[0] = 0.0;
    for (usize index = 1; index < samples.Size(); ++index) {
        distances[index] = distances[index - 1] +
                           Distance(samples[index - 1].translation, samples[index].translation);
    }

    isFinite = isFinite && math::IsFinite(Length());
    if (!isFinite) {
        context.Fail(RigNodeError::NotFinite);
    }

    return isFinite;
}

bool RigSplinePath::MeasureForChain(RigNodeContext& context, Span<Transform3d> reversed) noexcept {
    if (!reversed.IsEmpty()) {
        // 틀은 Z축 둘레로 반 바퀴 돌려 X축이 가는 쪽을 보게 한다.
        const Quatd halfTurn(0.0, 0.0, 1.0, 0.0);
        for (usize index = 0; index < reversed.Size(); ++index) {
            reversed[index] = samples[samples.Size() - 1 - index];
            reversed[index].rotation = reversed[index].rotation * halfTurn;
        }

        samples = reversed;
    }

    if (!Measure(context)) {
        return false;
    }

    if (!(Length() > NearlyZeroLength)) {
        context.Fail(RigNodeError::InvalidValue);
        return false;
    }

    return true;
}

double RigSplinePath::RatioAt(double distance) const noexcept {
    if (!(distance > 0.0)) {
        return 0.0;
    }

    if (distance >= Length()) {
        return 1.0;
    }

    // distances[low] <= distance < distances[high]다. 그래서 찾은 마디는 길이가 있다.
    usize low = 0;
    usize high = samples.Size() - 1;
    while (high - low > 1) {
        const usize middle = (low + high) / 2;
        (distances[middle] <= distance ? low : high) = middle;
    }

    const double part = (distance - distances[low]) / (distances[high] - distances[low]);
    return (static_cast<double>(low) + part) / Samples();
}

double RigSplinePath::RatioAtPart(double part) const noexcept {
    if (!(Length() > 0.0) || part >= 1.0) {
        return part;
    }

    return RatioAt(part * Length());
}

double RigSplinePath::DistanceAt(double ratio) const noexcept {
    const Spot spot = Find(ratio);
    return math::Lerp(distances[spot.segment], distances[After(spot.segment)], spot.part);
}

Vec3d RigSplinePath::At(double ratio) const noexcept {
    const Spot spot = Find(ratio);
    const Vec3d& start = samples[spot.segment].translation;
    const Vec3d& end = samples[After(spot.segment)].translation;
    return spot.part >= 1.0 ? end : Lerp(start, end, spot.part);
}

Vec3d RigSplinePath::DirectionAt(double ratio) const noexcept {
    const Spot spot = Find(ratio);
    const Vec3d start = DirectionOf(spot.segment);
    if (spot.part <= 0.0) {
        return start;
    }

    const Vec3d end = DirectionOf(After(spot.segment));
    return spot.part >= 1.0 ? end : Lerp(start, end, spot.part).NormalizedOr(start);
}

bool RigSplinePath::ReadFrame(RigNodeContext& context, double ratio,
                              Transform3d& out) const noexcept {
    const Spot spot = Find(ratio);
    const usize next = After(spot.segment);
    if (spot.part <= 0.0 || spot.part >= 1.0) {
        return ReadTransform(context, samples[spot.part <= 0.0 ? spot.segment : next], out);
    }

    Transform3d start;
    Transform3d end;
    if (!ReadTransform(context, samples[spot.segment], start) ||
        !ReadTransform(context, samples[next], end)) {
        return false;
    }

    out = BlendTransforms(start, end, spot.part);
    return true;
}

RigSplinePath::Spot RigSplinePath::Find(double ratio) const noexcept {
    if (samples.Size() < 2) {
        return Spot();
    }

    const double place = math::Clamp(ratio, 0.0, 1.0) * Samples();
    const usize segment = math::Min(static_cast<usize>(place), samples.Size() - 2);
    return Spot{segment, place - static_cast<double>(segment)};
}

usize RigSplinePath::After(usize sample) const noexcept {
    return math::Min(sample + 1, samples.Size() - 1);
}

bool RigSplinePath::IsClosed() const noexcept {
    return samples[0].translation == samples.Last().translation;
}

Vec3d RigSplinePath::DirectionInto(usize sample) const noexcept {
    // 닫힌 것은 첫 표본에서 마지막 표본의 앞으로 이어진다.
    const bool isStart = !(distances[0] < distances[sample] - NearlyZeroNumber);
    const usize to = isStart && IsClosed() ? samples.Size() - 1 : sample;
    const double limit = distances[to] - NearlyZeroNumber;
    if (!(distances[0] < limit)) {
        return Vec3d();
    }

    // distances[low] < limit <= distances[high]다.
    usize low = 0;
    usize high = to;
    while (high - low > 1) {
        const usize middle = (low + high) / 2;
        (distances[middle] < limit ? low : high) = middle;
    }

    return (samples[to].translation - samples[low].translation).NormalizedOr(Vec3d());
}

Vec3d RigSplinePath::DirectionOutOf(usize sample) const noexcept {
    const bool isEnd = !(distances[sample] + NearlyZeroNumber < Length());
    const usize from = isEnd && IsClosed() ? 0 : sample;
    const double limit = distances[from] + NearlyZeroNumber;
    if (!(limit < Length())) {
        return Vec3d();
    }

    // distances[low] <= limit < distances[high]다.
    usize low = from;
    usize high = samples.Size() - 1;
    while (high - low > 1) {
        const usize middle = (low + high) / 2;
        (distances[middle] <= limit ? low : high) = middle;
    }

    return (samples[high].translation - samples[from].translation).NormalizedOr(Vec3d());
}

Vec3d RigSplinePath::DirectionOf(usize sample) const noexcept {
    const Vec3d before = DirectionInto(sample);
    const Vec3d after = DirectionOutOf(sample);
    const Vec3d both = before + after;
    if (both.Length() > NearlyZeroNumber) {
        return both / both.Length();
    }

    return after;
}

bool ReadSamples(RigNodeContext& context, const RigValueView& spline,
                 Span<const Transform3d>& out) noexcept {
    out = spline.Values<Transform3d>();
    if (out.IsEmpty()) {
        context.Fail(RigNodeError::InvalidValue);
        return false;
    }

    return context.Spend(out.Size());
}

bool ReadSpline(RigNodeContext& context, const RigValueView& spline, RigSplinePath& out) noexcept {
    if (!ReadSamples(context, spline, out.samples)) {
        return false;
    }

    out.distances = context.Scratch<double>(out.samples.Size());
    return out.distances.Size() == out.samples.Size() && out.Measure(context);
}

bool RigSplineRange::Read(RigNodeContext& context, const RigValueView& minimumPin,
                          const RigValueView& maximumPin) noexcept {
    if (!ReadFinite(context, minimumPin, minimum) || !ReadFinite(context, maximumPin, maximum)) {
        return false;
    }

    minimum = math::Clamp(minimum, 0.0, 1.0);
    maximum = math::Clamp(maximum, 0.0, 1.0);
    isReversed = minimum > maximum;
    if (isReversed) {
        minimum = 1.0 - minimum;
        maximum = 1.0 - maximum;
    }

    return true;
}

} // namespace rocks::rig_nodes
