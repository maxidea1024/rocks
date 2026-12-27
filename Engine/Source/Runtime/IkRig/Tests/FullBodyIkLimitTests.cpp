#include "IkTestBody.h"

#include <Base/InitializerList.h>
#include <Core/Math/MathUtility.h>
#include <TestSupport/Test.h>

// 한 관절에 막힌 축과 범위가 있는 축을 섞어 적은 시험이다.
namespace rocks {

namespace {

using ik_test::BodyBone;
using ik_test::BodyRig;
using ik_test::RandomRotation;
using ik_test::RandomVector;

constexpr double AngleTolerance = 0.001;

// 관절이 입력 pose에서 돈 각이다(도). 설정과 같은 뜻이다(FullBodyIkLimit).
struct JointAngles {
    double x = 0.0;
    double y = 0.0;
    double z = 0.0;
};

JointAngles MeasureJoint(const BodyRig& rig, uint32 bone) noexcept {
    const Quatd local =
        rig.Rotation(static_cast<uint32>(rig.parents[bone])).Conjugate() * rig.Rotation(bone);
    const Quatd turn = Quatd(rig.local[bone].rotation).Conjugate() * local;
    // 본의 Z축이 기운 쪽에서 X와 Y를, Y축이 돌아간 쪽에서 Z를 읽는다.
    const Vec3d axisZ = turn.RotateVector(Vec3d::UnitZ());
    const Vec3d axisY = turn.RotateVector(Vec3d::UnitY());
    return {math::RadiansToDegrees(math::Atan2(-axisZ.y, axisZ.z)),
            math::RadiansToDegrees(math::Atan2(-axisZ.x, axisZ.z)),
            math::RadiansToDegrees(math::Atan2(-axisY.x, axisY.y))};
}

bool IsWithin(double angle, const FullBodyIkLimit& limit) noexcept {
    switch (limit.mode) {
    case FullBodyIkLimitMode::Free:
        return true;
    case FullBodyIkLimitMode::Limited:
        return angle >= static_cast<double>(limit.minimum) - AngleTolerance &&
               angle <= static_cast<double>(limit.maximum) + AngleTolerance;
    case FullBodyIkLimitMode::Locked:
        return math::Abs(angle) <= AngleTolerance;
    }

    return false;
}

bool IsAtEdge(double angle, const FullBodyIkLimit& limit) noexcept {
    return limit.mode == FullBodyIkLimitMode::Limited &&
           (math::Abs(angle - static_cast<double>(limit.minimum)) <= AngleTolerance ||
            math::Abs(angle - static_cast<double>(limit.maximum)) <= AngleTolerance);
}

constexpr FullBodyIkLimit Free;
constexpr FullBodyIkLimit Locked{FullBodyIkLimitMode::Locked, 0.0f, 0.0f};
constexpr FullBodyIkLimit Narrow{FullBodyIkLimitMode::Limited, -15.0f, 20.0f};
constexpr FullBodyIkLimit Wide{FullBodyIkLimitMode::Limited, -60.0f, 60.0f};
constexpr FullBodyIkLimit Huge{FullBodyIkLimitMode::Limited, -130.0f, 150.0f};

struct JointCase {
    FullBodyIkLimit x;
    FullBodyIkLimit y;
    FullBodyIkLimit z;
};

constexpr JointCase MixedJoints[] = {
    {Locked, Free, Wide},   {Free, Locked, Narrow}, {Locked, Narrow, Narrow},
    {Narrow, Locked, Wide}, {Narrow, Wide, Locked}, {Narrow, Free, Locked},
    {Narrow, Narrow, Free}, {Wide, Narrow, Narrow}, {Narrow, Free, Narrow},
    {Free, Free, Narrow},   {Free, Free, Locked},   {Huge, Narrow, Wide},
    {Huge, Huge, Narrow},   {Free, Huge, Locked},
};

} // namespace

TEST(FullBodyIk_MixedLimitsHoldTogether) {
    // 막힌 축과 범위가 있는 축을 어떻게 섞어도 풀고 나면 모두 범위 안이다.
    RandomStream random(101);
    for (const JointCase& joint : MixedJoints) {
        usize atEdge = 0;
        for (int32 trial = 0; trial < 60; ++trial) {
            BodyRig rig(random);
            rig.AddBodyGoal(BodyBone::LeftHand);
            rig.AddBodyGoal(BodyBone::RightFoot);
            REQUIRE(rig.Finish());
            FullBodyIkBone& elbow = rig.BoneSettings(BodyBone::LeftLowerArm);
            elbow.limitX = joint.x;
            elbow.limitY = joint.y;
            elbow.limitZ = joint.z;
            // 선호 각도가 관절을 범위 밖으로 멀리 돌려 놓는다. 반 바퀴 가까이 도는 것도 있다.
            elbow.usesPreferredAngles = true;
            elbow.preferredAngles = Vec3(RandomVector(random, 175.0));
            rig.settings.iterations = 1 + trial % 12;
            rig.goals[0].position = rig.Position(BodyBone::LeftUpperArm) +
                                    RandomVector(random, 1.0).NormalizedOr(Vec3d::UnitX()) * 15.0;
            CHECK(rig.Solve() == IkSolveOutcome::Changed);
            const JointAngles angles = MeasureJoint(rig, BodyBone::LeftLowerArm);
            CHECK(IsWithin(angles.x, joint.x));
            CHECK(IsWithin(angles.y, joint.y));
            CHECK(IsWithin(angles.z, joint.z));
            CHECK(rig.IsConsistent(1.0e-3));
            atEdge += IsAtEdge(angles.x, joint.x) || IsAtEdge(angles.y, joint.y) ||
                              IsAtEdge(angles.z, joint.z)
                          ? 1
                          : 0;
        }

        // 막기만 한 관절이 아니면 범위의 끝에 닿은 것이 있어야 시험이 뜻을 갖는다.
        const bool hasRange = joint.x.mode == FullBodyIkLimitMode::Limited ||
                              joint.y.mode == FullBodyIkLimitMode::Limited ||
                              joint.z.mode == FullBodyIkLimitMode::Limited;
        CHECK(!hasRange || atEdge > 0);
    }
}

TEST(FullBodyIk_LimitsMeasureTheirOwnSide) {
    // 양수의 범위는 본의 +X, −Y, +Z 둘레다. 한쪽만 열어 두면 그쪽으로만 돈다.
    RandomStream random(102);
    for (int32 axis = 0; axis < 3; ++axis) {
        for (const float side : {1.0f, -1.0f}) {
            usize turned = 0;
            for (int32 trial = 0; trial < 40; ++trial) {
                BodyRig rig(random);
                rig.AddBodyGoal(BodyBone::LeftHand);
                REQUIRE(rig.Finish());
                const FullBodyIkLimit open{FullBodyIkLimitMode::Limited,
                                           side > 0.0f ? 0.0f : -80.0f, side > 0.0f ? 80.0f : 0.0f};
                FullBodyIkBone& elbow = rig.BoneSettings(BodyBone::LeftLowerArm);
                elbow.limitX = axis == 0 ? open : Locked;
                elbow.limitY = axis == 1 ? open : Locked;
                elbow.limitZ = axis == 2 ? open : Locked;
                rig.settings.rootBehavior = FullBodyIkRootBehavior::PinToInput;
                rig.goals[0].position =
                    rig.Position(BodyBone::LeftUpperArm) +
                    RandomVector(random, 1.0).NormalizedOr(Vec3d::UnitX()) * 15.0;
                CHECK(rig.Solve() == IkSolveOutcome::Changed);
                const JointAngles angles = MeasureJoint(rig, BodyBone::LeftLowerArm);
                const double angle = axis == 0 ? angles.x : axis == 1 ? angles.y : angles.z;
                CHECK(angle * static_cast<double>(side) >= -AngleTolerance);
                turned += math::Abs(angle) > 1.0 ? 1 : 0;
            }

            CHECK(turned > 8);
        }
    }
}

TEST(FullBodyIk_ReachedLimitsStayPut) {
    // 목표가 조금 움직이면 결과도 조금 움직인다. 범위의 끝에 걸린 관절이 튀지 않는다.
    RandomStream random(103);
    for (const JointCase& joint : MixedJoints) {
        BodyRig rig(random);
        rig.AddBodyGoal(BodyBone::LeftHand);
        REQUIRE(rig.Finish());
        rig.settings.rootBehavior = FullBodyIkRootBehavior::PinToInput;
        FullBodyIkBone& elbow = rig.BoneSettings(BodyBone::LeftLowerArm);
        elbow.limitX = joint.x;
        elbow.limitY = joint.y;
        elbow.limitZ = joint.z;
        const Vec3d hand = rig.Position(BodyBone::LeftHand);
        const Vec3d direction = RandomVector(random, 1.0).NormalizedOr(Vec3d::UnitX());
        Quatd previous;
        for (int32 step = 0; step <= 200; ++step) {
            rig.Reload();
            rig.goals[0].position = hand + direction * (0.1 * static_cast<double>(step + 1));
            CHECK(rig.Solve() == IkSolveOutcome::Changed);
            const Quatd elbowRotation = rig.Rotation(BodyBone::LeftLowerArm);
            CHECK(step == 0 || AngularDistance(previous, elbowRotation) < 0.05);
            previous = elbowRotation;
        }
    }
}

} // namespace rocks
