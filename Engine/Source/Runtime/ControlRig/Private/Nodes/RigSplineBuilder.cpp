#include "RigSplineBuilder.h"

#include "RigAim.h"
#include "RigNumbers.h"
#include "RigSpatialMath.h"

#include <ControlRig/RigTransformMath.h>
#include <Core/Math/MathUtility.h>

namespace rocks::rig_nodes {

namespace {

// 길이가 1인 방향이다. 0에 가깝거나 유한하지 않으면 0이다.
Vec3d DirectionOf(const Vec3d& value) noexcept {
    const double length = LengthOf(ReadNumbers(RigValueType::Vec3, &value));
    return length > NearlyZeroNumber && math::IsFinite(length) ? value / length : Vec3d();
}

// rotation의 X축을 slope로 가장 짧게 돌린다. up이 0이 아니면 Y축을 up 쪽으로 굴린다.
Quatd TurnToSlope(const Quatd& rotation, const Vec3d& slope, const Vec3d& up) noexcept {
    const RigAimAxes axes{Vec3d(1.0, 0.0, 0.0), Vec3d(0.0, 1.0, 0.0)};
    return AimRotation(rotation, Vec3d(), axes, RigAimGoal{slope, RigTargetKind::Direction},
                       RigAimGoal{up, RigTargetKind::Direction});
}

} // namespace

void RigSplineBuilder::Place() noexcept {
    for (usize index = 0; index < samples.Size(); ++index) {
        const Spot spot = SpotOf(index);
        Vec3d slope;
        samples[index] = curve.Blended(spot.segment, spot.part);
        samples[index].translation = curve.At(spot.segment, spot.part, slope);
        slopes[index] = DirectionOf(slope);
    }

    CloseSeam();
    FillSlopes();
    // 채운 접선은 앞뒤가 다를 수 있다. 이음매는 첫 표본의 것이다.
    CloseSeam();
}

void RigSplineBuilder::LimitLength(Span<const Transform3d> rest, double compression,
                                   double stretch) noexcept {
    const RigPointCurve restCurve{rest, curve.type, curve.isClosed};
    const bool limitsBoth = compression > 0.0 && stretch > 0.0;
    const double longest = limitsBoth ? math::Max(compression, stretch) : stretch;
    Vec3d direction = slopes[0];
    Vec3d before = samples[0].translation;
    Vec3d unused;
    Vec3d restBefore = restCurve.At(0, 0.0, unused);
    for (usize index = 1; index < samples.Size(); ++index) {
        const Spot spot = SpotOf(index);
        const Vec3d restPlace = restCurve.At(spot.segment, spot.part, unused);
        const double spacing = Distance(restBefore, restPlace);
        restBefore = restPlace;

        const Vec3d place = samples[index].translation;
        direction = (place - before).NormalizedOr(direction, NearlyZeroNumber);
        const Vec3d& last = samples[index - 1].translation;
        const double reach = Dot(place - last, direction);
        double length = reach;
        if (compression > 0.0) {
            length = math::Max(length, spacing * compression);
        }

        if (longest > 0.0) {
            length = math::Min(length, spacing * longest);
        }

        // 고친 것이 없으면 자리를 비트까지 지킨다.
        if (length != reach || last != before) {
            samples[index].translation = last + direction * length;
        }

        before = place;
    }

    if (!curve.isClosed) {
        return;
    }

    const Vec3d gap = samples[0].translation - samples.Last().translation;
    const double count = static_cast<double>(samples.Size() - 1);
    for (usize index = 1; index < samples.Size(); ++index) {
        samples[index].translation += gap * (static_cast<double>(index) / count);
    }

    CloseSeam();
}

void RigSplineBuilder::Turn(RigSplineFrames frames) noexcept {
    if (frames == RigSplineFrames::Carried) {
        CarryFrames();
    } else {
        for (usize index = 0; index < samples.Size(); ++index) {
            const Quatd& blended = samples[index].rotation;
            samples[index].rotation = TurnToSlope(blended, slopes[index], blended.GetAxisY());
        }
    }

    CloseSeam();
}

RigSplineBuilder::Spot RigSplineBuilder::SpotOf(usize sample) const noexcept {
    const uint32 index = static_cast<uint32>(sample);
    const uint32 segment = math::Min(index / samplesPerSegment, curve.SegmentCount() - 1);
    return Spot{segment,
                static_cast<double>(index - segment * samplesPerSegment) / samplesPerSegment};
}

void RigSplineBuilder::FillSlopes() noexcept {
    // 뒤의 것으로 채우고, 끝에 남은 것은 앞의 것으로 채운다.
    for (usize index = slopes.Size() - 1; index-- > 0;) {
        if (slopes[index] == Vec3d()) {
            slopes[index] = slopes[index + 1];
        }
    }

    for (usize index = 1; index < slopes.Size(); ++index) {
        if (slopes[index] == Vec3d()) {
            slopes[index] = slopes[index - 1];
        }
    }

    if (slopes[0] != Vec3d()) {
        return;
    }

    for (usize index = 0; index < slopes.Size(); ++index) {
        slopes[index] = samples[index].rotation.GetAxisX();
    }
}

void RigSplineBuilder::CarryFrames() noexcept {
    samples[0].rotation = TurnToSlope(samples[0].rotation, slopes[0], Vec3d());
    double length = 0.0;
    for (usize index = 1; index < samples.Size(); ++index) {
        samples[index].rotation = TurnToSlope(samples[index - 1].rotation, slopes[index], Vec3d());
        length += Distance(samples[index - 1].translation, samples[index].translation);
    }

    if (!curve.isClosed) {
        return;
    }

    // 한 바퀴 돌아 남은 비틀림을 나눠 이음매를 잇는다.
    const Vec3d from = samples.Last().rotation.GetAxisY();
    const Vec3d to = samples[0].rotation.GetAxisY();
    const double twist = math::Atan2(Dot(Cross(from, to), slopes[0]), Dot(from, to));
    double walked = 0.0;
    for (usize index = 1; index < samples.Size(); ++index) {
        walked += Distance(samples[index - 1].translation, samples[index].translation);
        const double part =
            length > 0.0 ? walked / length
                         : static_cast<double>(index) / static_cast<double>(samples.Size() - 1);
        samples[index].rotation = NormalizedRigRotation(
            RotationAround(slopes[index], twist * part) * samples[index].rotation);
    }
}

void RigSplineBuilder::CloseSeam() noexcept {
    if (curve.isClosed) {
        samples.Last() = samples[0];
        slopes.Last() = slopes[0];
    }
}

} // namespace rocks::rig_nodes
