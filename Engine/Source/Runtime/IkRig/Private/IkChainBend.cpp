#include "IkChainBend.h"

#include <Base/InitializerList.h>
#include <Core/Math/MathUtility.h>
#include <IkRig/IkMath.h>

namespace rocks::ik_detail {

namespace {

using ik_math::AxisOf;
using ik_math::SafeNormal;

// 다리와 본의 축이 이보다 덜 나란하면 그 축으로 굽을 방향을 정한다. 세 축 가운데 하나는 언제나
// 0.58보다 작다.
constexpr double SidewaysAxis = 0.7;
// 사슬 길이의 이 비율보다 많이 벗어나 있으면 굽은 것으로 본다.
constexpr double StraightChainOffset = 0.01;

} // namespace

Vec3d StraightLimbBend(const Vec3d& limbDirection, const Quatd& startRotation) noexcept {
    for (const IkAxis axis : {IkAxis::X, IkAxis::Y, IkAxis::Z}) {
        const Vec3d candidate = AxisOf(startRotation, axis);
        if (math::Abs(Dot(candidate, limbDirection)) < SidewaysAxis) {
            return SafeNormal(Cross(candidate, limbDirection));
        }
    }

    return Vec3d::Zero();
}

usize FarthestFromLine(Span<const Vec3d> joints, const Vec3d& end, double& distance) noexcept {
    const Vec3d direction = SafeNormal(end - joints[0]);
    usize farthest = 0;
    distance = 0.0;
    for (usize joint = 1; joint + 1 < joints.Size(); ++joint) {
        const Vec3d offset = joints[joint] - joints[0];
        const double away = (offset - ProjectOntoUnit(offset, direction)).Length();
        if (farthest == 0 || away > distance) {
            farthest = joint;
            distance = away;
        }
    }

    return farthest;
}

double StraightChainPush(usize joint, usize count, double offset, double chainLength) noexcept {
    // 굽은 정도에 따라 이어지게 민다. 문턱을 넘나들어도 튀지 않는다.
    const double push = chainLength * StraightChainOffset - offset;
    if (push <= 0.0) {
        return 0.0;
    }

    const double along = static_cast<double>(joint) / static_cast<double>(count - 1);
    return push * 4.0 * along * (1.0 - along);
}

void BendStraightChain(Span<Vec3d> joints, const Vec3d& direction, double offset,
                       double chainLength) noexcept {
    for (usize joint = 1; joint + 1 < joints.Size(); ++joint) {
        const double push = StraightChainPush(joint, joints.Size(), offset, chainLength);
        if (push > 0.0) {
            joints[joint] += direction * push;
        }
    }
}

} // namespace rocks::ik_detail
