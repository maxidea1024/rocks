#include "FullBodyIkRun.h"
#include "IkMath.h"
#include "IkPointFit.h"

#include <Core/Math/MathUtility.h>
#include <Core/Math/Rotator.h>
#include <Core/Math/VectorUtility.h>

namespace rocks {

namespace {

// 눌린 비율을 원 모양의 곡선으로 바꾼다. 조금만 눌려도 빨리 굽는다(UE CircularEaseOut).
double EaseSquash(double squash) noexcept {
    return math::Sqrt(math::Max(0.0, 1.0 - math::Square(squash - 1.0)));
}

// 지금 각 current를 preferred까지 굽히는 데 모자라는 각이다. 이미 더 굽었으면 0이다.
double MissingBend(double preferred, double current) noexcept {
    const bool isBent = math::Abs(preferred) <= math::SmallNumber<double> ||
                        math::Abs(preferred) <= math::Abs(current);
    return isBent ? 0.0 : preferred - current;
}

} // namespace

FullBodyIkRun::FullBodyIkRun(const FullBodyIkSettings& settings, Span<const FullBodyIkJoint> joints,
                             Span<const uint32> order, Span<const FullBodyIkTarget> targets,
                             Span<FullBodyIkBody> bodies, Span<FullBodyIkPin> pins) noexcept
    : settings_(settings), joints_(joints), order_(order), targets_(targets), bodies_(bodies),
      pins_(pins), maxAngle_(math::DegreesToRadians(static_cast<double>(settings.maxAngle))),
      overRelaxation_(static_cast<double>(settings.overRelaxation)) {
}

void FullBodyIkRun::Solve(Span<Vec3d> points, Span<Vec3d> movedPoints) noexcept {
    if (settings_.rootBehavior == FullBodyIkRootBehavior::PrePull) {
        MoveWithGoals(points, movedPoints);
    }

    bool hasChainDepth = false;
    for (usize target = 0; target < targets_.Size(); ++target) {
        if (pins_[target].isActive) {
            BendTowardPreferredAngles(targets_[target], pins_[target]);
            hasChainDepth = hasChainDepth || targets_[target].chainDepth > 0;
        }
    }

    CloseJoints(1.0);
    for (usize target = 0; target < targets_.Size(); ++target) {
        if (pins_[target].isActive) {
            PullChain(targets_[target], pins_[target]);
        }
    }

    if (hasChainDepth && settings_.subIterations > 0) {
        for (FullBodyIkBody& body : bodies_) {
            body.isHeld = !body.isInChain;
        }

        SolvePasses(settings_.subIterations);
        for (FullBodyIkBody& body : bodies_) {
            body.isHeld = false;
        }
    }

    SolvePasses(settings_.iterations);
}

void FullBodyIkRun::MoveWithGoals(Span<Vec3d> points, Span<Vec3d> movedPoints) noexcept {
    usize count = 0;
    for (usize target = 0; target < targets_.Size(); ++target) {
        const FullBodyIkPin& pin = pins_[target];
        if (pin.isActive) {
            points[count] = pin.inputPosition;
            movedPoints[count] =
                Lerp(pin.inputPosition, pin.target, targets_[target].strengthAlpha);
            ++count;
        }
    }

    const FullBodyIkRootPrePull& pull = settings_.rootPrePull;
    const Span<const Vec3d> from = points.Left(count);
    const Span<const Vec3d> to = movedPoints.Left(count);
    const Vec3d fromCenter = ik_detail::CenterOf(from);
    const Vec3d toCenter = ik_detail::CenterOf(to);
    const Vec3d move = (toCenter - fromCenter) * Vec3d(pull.positionAxisAlpha) *
                       static_cast<double>(pull.positionAlpha);
    const Quatd turn = ik_detail::BlendRotation(
        Quatd::Identity(),
        ik_detail::ScaleRotation(ik_detail::FitRotation(from, to, fromCenter, toCenter),
                                 pull.rotationAxisAlpha),
        static_cast<double>(pull.rotationAlpha));
    const Vec3d origin = bodies_[0].position;
    for (FullBodyIkBody& body : bodies_) {
        body.position = origin + move + turn.RotateVector(body.position - origin);
        body.rotation = turn * body.rotation;
    }
}

void FullBodyIkRun::BendTowardPreferredAngles(const FullBodyIkTarget& target,
                                              const FullBodyIkPin& pin) noexcept {
    if (pin.chainRoot < 0) {
        return;
    }

    const FullBodyIkBody& root = bodies_[static_cast<usize>(pin.chainRoot)];
    const double current = Distance(root.position, pin.target);
    if (pin.chainLength <= math::SmallNumber<double> || current >= pin.chainLength) {
        return;
    }

    // 끄는 힘이 약한 목표는 그만큼 덜 굽힌다.
    const double squash =
        EaseSquash((pin.chainLength - current) / pin.chainLength) * target.strengthAlpha;
    if (squash <= math::SmallNumber<double>) {
        return;
    }

    for (int32 link = static_cast<int32>(target.body);;
         link = joints_[static_cast<usize>(link)].parent) {
        const FullBodyIkJoint& joint = joints_[static_cast<usize>(link)];
        FullBodyIkBody& body = bodies_[static_cast<usize>(link)];
        const FullBodyIkBody* parent =
            joint.parent < 0 ? nullptr : &bodies_[static_cast<usize>(joint.parent)];
        // 입력 pose의 관절에서 이미 돈 각이다. 굽히는 축과 같은 본의 축으로 잰다.
        const Quatd local =
            parent == nullptr ? body.rotation : parent->rotation.Conjugate() * body.rotation;
        const Quatd inputLocal = parent == nullptr
                                     ? body.inputRotation
                                     : parent->inputRotation.Conjugate() * body.inputRotation;
        auto angles = Rotator<double>::TryFromQuaternion(inputLocal.Conjugate() * local);
        if (joint.usesPreferredAngles && angles) {
            const Rotator<double>& preferred = joint.preferredAngles;
            const Rotator<double> bend(MissingBend(preferred.pitch * squash, angles.Value().pitch),
                                       MissingBend(preferred.yaw * squash, angles.Value().yaw),
                                       MissingBend(preferred.roll * squash, angles.Value().roll));
            body.rotation = ik_detail::Renormalize(body.rotation * bend.ToQuaternion());
        }

        if (link == pin.chainRoot) {
            break;
        }
    }
}

void FullBodyIkRun::PullChain(const FullBodyIkTarget& target, const FullBodyIkPin& pin) noexcept {
    const double alpha = target.pullChainAlpha * target.strengthAlpha *
                         static_cast<double>(settings_.pullChainAlpha);
    if (pin.chainRoot < 0 || pin.chainReach < math::SmallNumber<double> ||
        alpha < math::SmallNumber<double>) {
        return;
    }

    const FullBodyIkBody& root = bodies_[static_cast<usize>(pin.chainRoot)];
    const FullBodyIkBody& end = bodies_[target.body];
    const Vec3d start = root.position + root.rotation.RotateVector(root.boneOffset);
    const Vec3d current = end.position + end.rotation.RotateVector(pin.offset) - start;
    const Vec3d wanted = pin.target - start;
    const Quatd turn = ik_detail::BlendRotation(Quatd::Identity(),
                                                ik_detail::RotationBetween(current, wanted), alpha);
    const Vec3d stretch =
        ik_detail::SafeNormal(wanted) * ((wanted.Length() - current.Length()) * alpha);
    // 목표에 가까운 막대일수록 많이 옮긴다.
    double distance = 0.0;
    double length = pin.length;
    for (int32 link = static_cast<int32>(target.body);;
         link = joints_[static_cast<usize>(link)].parent) {
        const usize index = static_cast<usize>(link);
        FullBodyIkBody& body = bodies_[index];
        if (CanMove(index)) {
            body.position = start + turn.RotateVector(body.position - start) +
                            stretch * (1.0 - distance / pin.chainReach);
        }

        if (CanTurn(index)) {
            body.rotation = turn * body.rotation;
        }

        if (link == pin.chainRoot) {
            break;
        }

        distance += length;
        length = body.length;
    }
}

} // namespace rocks
