#include "RigTestHierarchy.h"

#include "../Private/RigAngles.h"

#include <Core/Math/MathUtility.h>

using namespace rocks;
using namespace rocks::rig_test;

namespace rig_angles_tests_file {

namespace {

constexpr RigRotationOrder AllOrders[] = {RigRotationOrder::XYZ, RigRotationOrder::XZY,
                                          RigRotationOrder::YXZ, RigRotationOrder::YZX,
                                          RigRotationOrder::ZXY, RigRotationOrder::ZYX};

constexpr double LockedAngles[] = {90.0, -90.0, 270.0};

bool NearAngles(const Rotator<double>& left, const Rotator<double>& right,
                double tolerance = 1.0e-6) noexcept {
    return math::Abs(left.pitch - right.pitch) < tolerance &&
           math::Abs(left.yaw - right.yaw) < tolerance &&
           math::Abs(left.roll - right.roll) < tolerance;
}

} // namespace

TEST(RigAngles_DefaultOrderIsTheRotator) {
    const Rotator<double> angles(20.0, 130.0, -70.0);
    CHECK(NearRotation(RigRotationFromAngles(angles, RigRotationOrder::XYZ), angles.ToQuaternion(),
                       1.0e-12));
}

// 먼저 돌리는 축이 다르면 결과도 다르다. 90°씩 돌린 앞 방향을 손으로 구한 값과 견준다.
TEST(RigAngles_OrderDecidesTheResult) {
    // yaw 90°는 앞(+X)을 오른쪽(+Y)으로, roll 90°는 오른쪽을 아래(−Z)로 보낸다.
    const Rotator<double> angles(0.0, 90.0, 90.0);
    const Vec3d forward(1.0, 0.0, 0.0);
    const Vec3d rollFirst =
        RigRotationFromAngles(angles, RigRotationOrder::XYZ).RotateVector(forward);
    CHECK((rollFirst - Vec3d(0.0, 1.0, 0.0)).Length() < 1.0e-12);
    const Vec3d yawFirst =
        RigRotationFromAngles(angles, RigRotationOrder::ZYX).RotateVector(forward);
    CHECK((yawFirst - Vec3d(0.0, 0.0, -1.0)).Length() < 1.0e-12);
}

// 여섯 차례를 한 축씩 돌린 것의 곱과 견준다. 먼저 돌리는 것이 오른쪽이다.
TEST(RigAngles_EveryOrderIsItsAxesInTurn) {
    const Quatd x = Rotator<double>(0.0, 0.0, 25.0).ToQuaternion();
    const Quatd y = Rotator<double>(-40.0, 0.0, 0.0).ToQuaternion();
    const Quatd z = Rotator<double>(0.0, 65.0, 0.0).ToQuaternion();
    const Rotator<double> angles(-40.0, 65.0, 25.0);
    const auto rotated = [&angles](RigRotationOrder order) noexcept {
        return RigRotationFromAngles(angles, order);
    };
    CHECK(NearRotation(rotated(RigRotationOrder::XYZ), z * y * x));
    CHECK(NearRotation(rotated(RigRotationOrder::XZY), y * z * x));
    CHECK(NearRotation(rotated(RigRotationOrder::YXZ), z * x * y));
    CHECK(NearRotation(rotated(RigRotationOrder::YZX), x * z * y));
    CHECK(NearRotation(rotated(RigRotationOrder::ZXY), y * x * z));
    CHECK(NearRotation(rotated(RigRotationOrder::ZYX), x * y * z));
}

TEST(RigAngles_RoundTripKeepsTheTurns) {
    RandomStream random(11);
    const auto number = [&random](double range) noexcept {
        return range * (2.0 * random.NextDouble01() - 1.0);
    };
    for (const RigRotationOrder order : AllOrders) {
        for (int32 round = 0; round < 200; ++round) {
            // 어느 축이든 여러 바퀴를 돈 값이다. 조금 다른 앞 값에서 찾으면 그대로 돌아온다.
            const Rotator<double> angles(number(900.0), number(900.0), number(900.0));
            const Quatd rotation = RigRotationFromAngles(angles, order);
            const Rotator<double> previous(angles.pitch + number(1.0), angles.yaw + number(1.0),
                                           angles.roll + number(1.0));
            const Rotator<double> found = RigAnglesFromRotation(rotation, order, previous);
            CHECK(NearRotation(RigRotationFromAngles(found, order), rotation));
            // 짐벌이 잠긴 자리 가까이에서는 두 축을 나누는 방법이 여럿이다.
            const double middle =
                order == RigRotationOrder::XYZ || order == RigRotationOrder::ZYX   ? angles.pitch
                : order == RigRotationOrder::XZY || order == RigRotationOrder::YZX ? angles.yaw
                                                                                   : angles.roll;
            if (math::Abs(math::Cos(math::DegreesToRadians(middle))) > 0.2) {
                CHECK(NearAngles(found, angles));
            }
        }
    }
}

TEST(RigAngles_FarPreviousStillGivesTheRotation) {
    RandomStream random(12);
    for (const RigRotationOrder order : AllOrders) {
        for (int32 round = 0; round < 100; ++round) {
            const Quatd rotation = RandomTransform(random).rotation;
            const Rotator<double> found =
                RigAnglesFromRotation(rotation, order, Rotator<double>(1000.0, -2000.0, 500.0));
            CHECK(NearRotation(RigRotationFromAngles(found, order), rotation));
            CHECK(math::Abs(found.yaw + 2000.0) <= 360.0 &&
                  math::Abs(found.pitch - 1000.0) <= 360.0 &&
                  math::Abs(found.roll - 500.0) <= 360.0);
        }
    }
}

// 잠긴 자리에서 먼저 도는 축은 앞 값을 지킨다. 컨트롤을 90°에서 끌어도 다른 축이 튀지 않는다.
TEST(RigAngles_GimbalKeepsTheFirstAxis) {
    for (const RigRotationOrder order : AllOrders) {
        for (const double middle : LockedAngles) {
            Rotator<double> angles(35.0, 35.0, 35.0);
            (order == RigRotationOrder::XYZ || order == RigRotationOrder::ZYX   ? angles.pitch
             : order == RigRotationOrder::XZY || order == RigRotationOrder::YZX ? angles.yaw
                                                                                : angles.roll) =
                middle;
            const Quatd rotation = RigRotationFromAngles(angles, order);
            const Rotator<double> found = RigAnglesFromRotation(rotation, order, angles);
            CHECK(NearAngles(found, angles, 1.0e-4));
            CHECK(NearRotation(RigRotationFromAngles(found, order), rotation));
        }
    }
}

} // namespace rig_angles_tests_file
