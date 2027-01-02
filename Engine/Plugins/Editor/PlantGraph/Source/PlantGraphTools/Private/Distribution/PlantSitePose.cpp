// 놓은 것이 향할 쪽(Docs/Design/Foliage 17.14절).
#include "PlantSitePose.h"

#include <Core/Math/Interval.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Matrix4.h>

namespace rocks::plant {

namespace {

// direction을 normal에 수직인 면으로 눕히는 회전이다. 나란하면 돌지 않는다.
Quat FlattenTo(const Vec3& direction, const Vec3& normal) noexcept {
    const Vec3 axis = normal.NormalizedOr(Vec3());
    const Vec3 flat = direction - axis * Dot(axis, direction);
    return flat.Length() > 1.0e-4f ? TurnBetween(direction, flat) : Quat::Identity();
}

Quat TurnToTarget(const PlantOrientationTarget& target, const PlantBranchSpot& spot,
                  const Vec3& direction) noexcept {
    Quat turn = Quat::Identity();
    switch (target.kind) {
    case PlantOrientationKind::Axis:
        turn = TurnBetween(direction, target.axis);
        break;
    case PlantOrientationKind::AxisFlatten:
        turn = FlattenTo(direction, target.axis);
        break;
    case PlantOrientationKind::BranchUp:
        turn = TurnBetween(direction, spot.frame.up);
        break;
    case PlantOrientationKind::BranchUpFlatten:
        turn = FlattenTo(direction, spot.frame.up);
        break;
    case PlantOrientationKind::BranchDirection:
        turn = TurnBetween(direction, spot.frame.apical);
        break;
    case PlantOrientationKind::LightOptimal:
        turn = TurnBetween(direction, spot.lightOptimal);
        break;
    case PlantOrientationKind::LightAvoid:
        turn = TurnBetween(direction, spot.lightSuboptimal);
        break;
    }

    return Slerp(Quat::Identity(), turn, target.strength);
}

float BlendPosition(PlantOrientationBasis basis, const PlantSiteGradients& gradients,
                    const Vec3& direction) noexcept {
    switch (basis) {
    case PlantOrientationBasis::PlantGradient:
        return gradients.plant;
    case PlantOrientationBasis::PlantGradientNormalized:
        return gradients.plantNormalized;
    case PlantOrientationBasis::BranchGradient:
        return gradients.branch;
    case PlantOrientationBasis::BranchGradientNormalized:
        return gradients.branchNormalized;
    case PlantOrientationBasis::Upwardness:
        break;
    }

    return (math::Clamp(direction.z, -1.0f, 1.0f) + 1.0f) * 0.5f;
}

// direction을 entry대로 돌리는 회전이다.
Quat TurnOfEntry(const PlantOrientationEntry& entry, const PlantBranchSpot& spot,
                 const PlantSiteGradients& gradients, const Vec3& direction) noexcept {
    const Quat start = entry.isDual ? TurnToTarget(entry.start, spot, direction) : Quat::Identity();
    const Quat end = TurnToTarget(entry.target, spot, direction);
    // 키를 모두 지운 곡선은 끝까지 돌린다.
    const float blend =
        entry.blendCurve.Evaluate(BlendPosition(entry.blendBasis, gradients, direction), 1.0f);
    return Slerp(start, end, math::IsFinite(blend) ? math::Clamp(blend, 0.0f, 1.0f) : 1.0f);
}

void TurnPose(const Quat& turn, PlantSitePose& pose) noexcept {
    pose.aim = turn.RotateVector(pose.aim).NormalizedOr(pose.aim);
    pose.face = turn.RotateVector(pose.face).NormalizedOr(pose.face);
}

Vec3 AxisOfTurn(PlantTurnAxis axis, const PlantSitePose& pose) noexcept {
    const Vec3 face = PerpendicularTo(pose.aim, pose.face);
    switch (axis) {
    case PlantTurnAxis::Roll:
        return pose.aim;
    case PlantTurnAxis::Pitch:
        return Cross(pose.aim, face);
    case PlantTurnAxis::Yaw:
        break;
    }

    return face;
}

template <class Uses>
bool AnyEntry(const PlantOrientationSettings& settings, Uses&& uses) noexcept {
    for (const PlantOrientationEntry& entry : settings.aims) {
        if (uses(entry)) {
            return true;
        }
    }

    for (const PlantOrientationEntry& entry : settings.faces) {
        if (uses(entry)) {
            return true;
        }
    }

    return false;
}

} // namespace

void OrientPlantSite(const PlantOrientationSettings& settings, const PlantBranchSpot& spot,
                     const PlantSiteGradients& gradients, bool isTip, const PlantSiteDraw& draw,
                     PlantSitePose& pose) noexcept {
    if (isTip && settings.isTipAimAligned) {
        pose.aim = spot.frame.apical;
    }

    if (isTip && settings.isTipFaceAligned) {
        pose.face = spot.frame.up;
    }

    for (const PlantOrientationEntry& entry : settings.aims) {
        if (!isTip || entry.affectsTip) {
            TurnPose(TurnOfEntry(entry, spot, gradients, pose.aim), pose);
        }
    }

    for (const PlantOrientationEntry& entry : settings.faces) {
        if (!isTip || entry.affectsTip) {
            const Quat turn = TurnOfEntry(entry, spot, gradients, pose.face);
            pose.face = turn.RotateVector(pose.face).NormalizedOr(pose.face);
        }
    }

    for (usize at = 0; at < settings.turns.Size(); ++at) {
        const PlantTurnEntry& entry = settings.turns[at];
        // 항목의 차례를 함께 넣어, 씨앗이 같은 항목들도 따로 뽑는다.
        const float amount =
            PlantRandom(entry.randomSeed)
                .Value(draw.key, PlantRandomUse::SiteTurn, static_cast<uint32>(at), draw.index);
        TurnPose(TurnAbout(AxisOfTurn(entry.axis, pose),
                           math::DegreesToRadians(entry.angle.Interpolate(amount))),
                 pose);
    }
}

Quat RotationOfPlantSite(const PlantSite& site) noexcept {
    const Vec3& z = site.aim;
    const Vec3 y = PerpendicularTo(z, site.face);
    const Vec3 x = Cross(y, z);
    auto rotation = Quat::TryFromRotationMatrix(
        Mat4::FromRows(Vec4(x.x, x.y, x.z, 0.0f), Vec4(y.x, y.y, y.z, 0.0f),
                       Vec4(z.x, z.y, z.z, 0.0f), Vec4(0.0f, 0.0f, 0.0f, 1.0f)));
    return rotation ? rotation.Value() : Quat::Identity();
}

bool UsesPlantLight(const PlantOrientationSettings& settings) noexcept {
    const auto isLight = [](const PlantOrientationTarget& target) noexcept {
        return target.kind == PlantOrientationKind::LightOptimal ||
               target.kind == PlantOrientationKind::LightAvoid;
    };
    return AnyEntry(settings, [&](const PlantOrientationEntry& entry) noexcept {
        return isLight(entry.target) || (entry.isDual && isLight(entry.start));
    });
}

bool UsesNormalizedGradients(const PlantOrientationSettings& settings) noexcept {
    return AnyEntry(settings, [](const PlantOrientationEntry& entry) noexcept {
        return entry.blendBasis == PlantOrientationBasis::PlantGradientNormalized ||
               entry.blendBasis == PlantOrientationBasis::BranchGradientNormalized;
    });
}

} // namespace rocks::plant
