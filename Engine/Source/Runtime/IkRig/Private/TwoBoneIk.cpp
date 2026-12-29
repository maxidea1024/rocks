#include "IkChainBend.h"
#include "TwoBoneMath.h"

#include <Core/Math/MathUtility.h>
#include <Core/Math/VectorUtility.h>
#include <IkRig/IkMath.h>
#include <IkRig/TwoBoneIk.h>

namespace rocks {

namespace {

using ik_math::SafeNormal;

// 늘이는 구간이 이보다 좁으면 늘이지 않는다.
constexpr double MinimumStretchRange = 1.0e-4;

double StretchOf(const TwoBoneIkInput& input, double distance) noexcept {
    const double length = input.upperLength + input.lowerLength;
    const double range = input.maximumStretch - input.stretchStart;
    if (!input.allowsStretch || input.maximumStretch <= 1.0 || range <= MinimumStretchRange) {
        return 1.0;
    }

    const double amount = math::Clamp((distance / length - input.stretchStart) / range, 0.0, 1.0);
    return 1.0 + (input.maximumStretch - 1.0) * amount;
}

// result.direction에 수직인 굽을 방향과, joint가 그 선 위에 있는지를 적는다.
void ChooseBend(const TwoBoneIkInput& input, TwoBoneIkResult& result) noexcept {
    const Vec3d direction = result.direction;
    const Vec3d joint = input.joint - input.root;
    const Vec3d current = (joint - ProjectOntoUnit(joint, direction))
                              .NormalizedOr(Vec3d::Zero(), ik_detail::MinimumBendOffset);
    result.isStraight = current == Vec3d::Zero();
    const Vec3d wanted = SafeNormal(input.bend);
    const Vec3d given = SafeNormal(wanted - ProjectOntoUnit(wanted, direction));
    if (given != Vec3d::Zero()) {
        result.bend = given;
    } else {
        result.bend = result.isStraight ? ik_detail::StraightLimbBend(direction, input.rootRotation)
                                        : current;
    }
}

} // namespace

bool SolveTwoBoneIk(const TwoBoneIkInput& input, TwoBoneIkResult& result) noexcept {
    if (input.upperLength + input.lowerLength <= math::KindaSmallNumber<double>) {
        return false;
    }

    result.direction = ik_detail::TwoBoneDirection(input.root, input.joint, input.end, input.goal);
    if (result.direction == Vec3d::Zero()) {
        // 모두 한 점에 있다. 길이만 있으므로 뿌리 본의 앞으로 편다.
        result.direction = input.rootRotation.GetAxisX();
    }

    const double distance = Distance(input.goal, input.root);
    const double stretch = StretchOf(input, distance);
    ChooseBend(input, result);
    ik_detail::PlaceTwoBones(input.root, result.direction, result.bend, input.upperLength * stretch,
                             input.lowerLength * stretch, distance, result.joint, result.end);
    return true;
}

} // namespace rocks
