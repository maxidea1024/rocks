#include "FullBodyIkRun.h"
#include "IkMath.h"

#include <Core/Math/MathUtility.h>
#include <Core/Math/VectorUtility.h>

namespace rocks {

namespace {

// 두 축이 이보다 나란하면 맞은 것으로 본다(사인).
constexpr double AlignedAxes = 1.0e-8;

// from에서 to까지 axis 둘레로 잰 각이다. 셋 모두 단위이거나 0이고 from과 to는 axis에 수직이다.
double SignedAngle(const Vec3d& from, const Vec3d& to, const Vec3d& axis) noexcept {
    return math::Atan2(Dot(Cross(from, to), axis), Dot(from, to));
}

// axis에 수직인 평면에 비친 방향이다. axis는 단위다. axis와 나란하면 0이다.
Vec3d FlatDirection(const Vec3d& direction, const Vec3d& axis) noexcept {
    return ik_detail::SafeNormal(direction - ProjectOntoUnit(direction, axis));
}

} // namespace

void FullBodyIkRun::SolvePasses(int32 count) noexcept {
    for (int32 pass = 0; pass < count; ++pass) {
        for (usize target = 0; target < targets_.Size(); ++target) {
            if (pins_[target].isActive) {
                SolvePin(targets_[target], pins_[target]);
            }
        }

        for (const uint32 body : order_) {
            if (bodies_[body].isUsed) {
                SolveJoint(body);
            }
        }

        // 마지막에는 뿌리에서 끝으로 가며 각도 제한을 정확히 지킨다.
        for (usize link = order_.Size(); pass == count - 1 && link-- > 0;) {
            if (bodies_[order_[link]].isUsed && !bodies_[order_[link]].isHeld) {
                LimitJoint(order_[link], true);
            }
        }

        if (!settings_.allowsStretch) {
            // 절반을 지날 때까지 점점 엄하게 막는다.
            CloseJoints(math::Min(1.0, 2.0 * static_cast<double>(pass + 1) / count));
        }
    }
}

void FullBodyIkRun::SolvePin(const FullBodyIkTarget& target, const FullBodyIkPin& pin) noexcept {
    if (target.strengthAlpha <= math::KindaSmallNumber<double> || IsFixed(target.body)) {
        return;
    }

    FullBodyIkBody& body = bodies_[target.body];
    const auto missing = [&]() noexcept {
        return (pin.target - body.position - body.rotation.RotateVector(pin.offset)) *
               target.strengthAlpha;
    };
    Push(target.body, missing(), body.rotation.RotateVector(pin.offset));
    // 돌리고 남은 거리는 옮긴다. 목표에 닿아야 하므로 뻣뻣한 것은 보지 않는다.
    body.position += missing() * overRelaxation_;
}

void FullBodyIkRun::SolveJoint(usize index) noexcept {
    const usize parentIndex = static_cast<usize>(joints_[index].parent);
    const FullBodyIkBody& body = bodies_[index];
    const FullBodyIkBody& parent = bodies_[parentIndex];
    const double inverseMass = body.inverseMass + parent.inverseMass;
    if ((body.isHeld && parent.isHeld) || inverseMass <= math::SmallNumber<double>) {
        return;
    }

    // 두 막대에서 본 관절의 자리가 벌어진 만큼을 무게에 따라 나누어 당긴다.
    const Vec3d parentOffset = parent.rotation.RotateVector(body.offsetInParent);
    const Vec3d bodyOffset = body.rotation.RotateVector(body.boneOffset);
    const Vec3d gap = body.position + bodyOffset - parent.position - parentOffset;
    const Vec3d parentChange = gap * (parent.inverseMass / inverseMass);
    const Vec3d bodyChange = gap * (-body.inverseMass / inverseMass);
    Push(parentIndex, parentChange, parentOffset);
    Push(index, bodyChange, bodyOffset);
    LimitJoint(index, false);
    Move(parentIndex, parentChange);
    Move(index, bodyChange);
}

void FullBodyIkRun::LimitJoint(usize index, bool isExact) noexcept {
    const FullBodyIkJoint& joint = joints_[index];
    const bool isLimited = joint.x.isLimited || joint.y.isLimited || joint.z.isLimited;
    const int32 lockedAxes =
        (joint.x.isLocked ? 1 : 0) + (joint.y.isLocked ? 1 : 0) + (joint.z.isLocked ? 1 : 0);
    if (!isLimited && lockedAxes == 0) {
        return;
    }

    FullBodyIkBody& body = bodies_[index];
    const usize parentIndex = static_cast<usize>(joint.parent);
    const FullBodyIkBody& parent = bodies_[parentIndex];
    // 부모만 따라 돌았을 때의 회전이다. 각은 여기에서 잰다.
    const Quatd inputLocal = parent.inputRotation.Conjugate() * body.inputRotation;
    Quatd rest = parent.rotation * inputLocal;
    if (lockedAxes == 3) {
        if (isExact) {
            body.rotation = rest;
            return;
        }

        const Quatd error = body.rotation * rest.Conjugate();
        const Vec3d turn = Vec3d(error.x, error.y, error.z) * (error.w < 0.0 ? -1.0 : 1.0);
        Turn(parentIndex, turn * (1.0 - joints_[parentIndex].rotationStiffness));
        Turn(index, turn * (joint.rotationStiffness - 1.0));
        return;
    }

    // 두 축이 막혔으면 남은 축을 맞춘다(경첩). 하나만 막힌 관절은 없다(FullBodyIkAxis).
    if (lockedAxes == 2) {
        if (!joint.x.isLocked) {
            AlignAxes(index, rest.GetAxisX(), body.rotation.GetAxisX(), isExact);
        } else if (!joint.y.isLocked) {
            AlignAxes(index, rest.GetAxisY(), body.rotation.GetAxisY(), isExact);
        } else {
            AlignAxes(index, rest.GetAxisZ(), body.rotation.GetAxisZ(), isExact);
        }

        rest = parent.rotation * inputLocal;
    }

    if (isExact) {
        LimitAxesExactly(index, rest);
    } else {
        LimitAxesTogether(index, rest);
    }
}

void FullBodyIkRun::LimitAxesTogether(usize index, const Quatd& rest) noexcept {
    const FullBodyIkJoint& joint = joints_[index];
    const FullBodyIkBody& body = bodies_[index];
    // 축마다의 각은 고치기 전에 한꺼번에 잰다.
    const Vec3d restX = rest.GetAxisX();
    const Vec3d restY = rest.GetAxisY();
    const Vec3d restZ = rest.GetAxisZ();
    const Vec3d bodyY = body.rotation.GetAxisY();
    const Vec3d bodyZ = body.rotation.GetAxisZ();
    const auto limit = [&](const FullBodyIkAxis& axis, const Vec3d& around, const Vec3d& from,
                           const Vec3d& to) noexcept {
        const Vec3d flat = FlatDirection(to, around);
        const double angle = SignedAngle(from, flat, around);
        if (axis.isLimited && (angle < axis.minimum || angle > axis.maximum)) {
            const double nearest = angle < axis.minimum ? axis.minimum : axis.maximum;
            AlignAxes(index, Quatd::FromUnitAxisAngle(around, nearest).RotateVector(from), flat,
                      false);
        }
    };
    limit(joint.x, restX, restZ, bodyZ);
    // UE와 같이 Y의 각은 −Y 둘레로 잰다.
    limit(joint.y, -restY, restZ, bodyZ);
    limit(joint.z, restZ, restY, bodyY);
}

void FullBodyIkRun::LimitAxesExactly(usize index, const Quatd& rest) noexcept {
    const FullBodyIkJoint& joint = joints_[index];
    Quatd& rotation = bodies_[index].rotation;
    const auto turn = [&rotation](const Vec3d& around, double angle) noexcept {
        rotation = ik_detail::Renormalize(Quatd::FromUnitAxisAngle(around, angle) * rotation);
    };
    const Vec3d restZ = rest.GetAxisZ();
    // X와 Y는 본의 Z축이 기운 각이다. 하나를 0 쪽으로 돌리면 다른 것의 각도 줄기만 하므로 차례로
    // 돌리면 둘 다 맞는다.
    const auto limitTilt = [&](const FullBodyIkAxis& axis, const Vec3d& around) noexcept {
        const double angle = SignedAngle(restZ, FlatDirection(rotation.GetAxisZ(), around), around);
        if (axis.isLimited && (angle < axis.minimum || angle > axis.maximum)) {
            turn(around, (angle < axis.minimum ? axis.minimum : axis.maximum) - angle);
        }
    };
    limitTilt(joint.x, rest.GetAxisX());
    limitTilt(joint.y, -rest.GetAxisY());

    const Vec3d restY = rest.GetAxisY();
    const Vec3d bodyY = rotation.GetAxisY();
    const double twist = SignedAngle(restY, FlatDirection(bodyY, restZ), restZ);
    if (!joint.z.isLimited || (twist >= joint.z.minimum && twist <= joint.z.maximum)) {
        return;
    }

    const double nearest = twist < joint.z.minimum ? joint.z.minimum : joint.z.maximum;
    const bool isTiltBound =
        joint.x.isLimited || joint.x.isLocked || joint.y.isLimited || joint.y.isLocked;
    if (!isTiltBound) {
        turn(restZ, nearest - twist);
        return;
    }

    // restZ 둘레로 돌리면 앞에서 맞춘 기운 각이 틀어진다. 본의 Z축 둘레로 돌려, 위에서 본 Y축이
    // wanted 쪽에 오게 한다.
    const Vec3d bodyZ = rotation.GetAxisZ();
    const Vec3d wanted = Quatd::FromUnitAxisAngle(restZ, nearest).RotateVector(restY);
    const double upright = Dot(bodyZ, restZ);
    const Vec3d axisY = ik_detail::SafeNormal(wanted * upright - restZ * Dot(bodyZ, wanted));
    // 본의 Z축이 restZ에 수직이면 Y축의 방향이 정해지지 않는다.
    if (math::Abs(upright) > AlignedAxes && axisY != Vec3d::Zero()) {
        turn(bodyZ, SignedAngle(bodyY, upright < 0.0 ? -axisY : axisY, bodyZ));
    }
}

void FullBodyIkRun::AlignAxes(usize index, const Vec3d& parentAxis, const Vec3d& childAxis,
                              bool isExact) noexcept {
    FullBodyIkBody& body = bodies_[index];
    if (isExact) {
        body.rotation = ik_detail::Renormalize(ik_detail::RotationBetween(childAxis, parentAxis) *
                                               body.rotation);
        return;
    }

    const Vec3d turn = Cross(parentAxis, childAxis);
    if (turn.Length() < AlignedAxes) {
        return;
    }

    const usize parentIndex = static_cast<usize>(joints_[index].parent);
    Turn(parentIndex, turn * (1.0 - joints_[parentIndex].rotationStiffness));
    Turn(index, turn * (joints_[index].rotationStiffness - 1.0));
}

void FullBodyIkRun::CloseJoints(double amount) noexcept {
    for (usize link = order_.Size(); link-- > 0;) {
        const usize index = order_[link];
        FullBodyIkBody& body = bodies_[index];
        if (!body.isUsed) {
            continue;
        }

        const FullBodyIkBody& parent = bodies_[static_cast<usize>(joints_[index].parent)];
        const Vec3d gap = body.position + body.rotation.RotateVector(body.boneOffset) -
                          parent.position - parent.rotation.RotateVector(body.offsetInParent);
        body.position -= gap * amount;
    }
}

bool FullBodyIkRun::IsFixed(usize body) const noexcept {
    return bodies_[body].isHeld || bodies_[body].inverseMass <= math::SmallNumber<double>;
}

bool FullBodyIkRun::CanMove(usize body) const noexcept {
    return !IsFixed(body) && joints_[body].positionStiffness < 1.0;
}

bool FullBodyIkRun::CanTurn(usize body) const noexcept {
    return !IsFixed(body) && joints_[body].rotationStiffness < 1.0;
}

void FullBodyIkRun::Move(usize index, const Vec3d& change) noexcept {
    if (CanMove(index)) {
        bodies_[index].position +=
            change * ((1.0 - joints_[index].positionStiffness) * overRelaxation_);
    }
}

void FullBodyIkRun::Push(usize index, const Vec3d& push, const Vec3d& offset) noexcept {
    // "Detailed Rigid Body Simulation with Extended Position Based Dynamics", 식 8.
    Turn(index, Cross(offset, push) * (bodies_[index].inverseMass *
                                       (1.0 - joints_[index].rotationStiffness) * overRelaxation_));
}

void FullBodyIkRun::Turn(usize index, const Vec3d& turn) noexcept {
    if (!CanTurn(index)) {
        return;
    }

    const double angle = turn.Length();
    const Vec3d limited = angle > maxAngle_ ? turn * (maxAngle_ / angle) : turn;
    // 작은 회전을 더하면 길이가 조금 늘어난다.
    Quatd& rotation = bodies_[index].rotation;
    const Quatd change = Quatd(limited.x, limited.y, limited.z, 0.0) * rotation;
    rotation =
        ik_detail::Renormalize(Quatd(rotation.x + change.x * 0.5, rotation.y + change.y * 0.5,
                                     rotation.z + change.z * 0.5, rotation.w + change.w * 0.5));
}

} // namespace rocks
