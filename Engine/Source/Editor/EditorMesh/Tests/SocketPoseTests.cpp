#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../Private/Sockets/SocketPose.h"

#include <Base/InitializerList.h>
#include <Core/Math/MathUtility.h>
#include <Platform/PlatformMath.h>
#include <TestSupport/Test.h>

// 소켓 회전 계산 시험이다(Docs/Design/MeshEditor 16.7절 3·5).
using namespace rocks;

namespace socket_pose_tests_file {

using editor::SocketPose;
using editor::SocketRotationOnSurface;
using editor::TurnSocket;

namespace {

constexpr double AngleTolerance = 1.0e-6;
constexpr double AxisTolerance = 1.0e-6;

bool SameAngles(const Optional<Rotator<double>>& rotation, double pitch, double yaw,
                double roll) noexcept {
    return rotation.HasValue() && math::Abs(rotation.Value().pitch - pitch) <= AngleTolerance &&
           math::Abs(rotation.Value().yaw - yaw) <= AngleTolerance &&
           math::Abs(rotation.Value().roll - roll) <= AngleTolerance;
}

Quatd TurnAbout(const Vec3d& axis, double degrees) noexcept {
    return Quatd::FromUnitAxisAngle(axis, math::DegreesToRadians(degrees));
}

} // namespace

// 돌림은 메시 공간의 축으로 하고, 각은 앞 각에서 가장 가까운 값이다.
TEST(SocketPose_TurnKeepsNearestAngles) {
    SocketPose pose;
    CHECK(SameAngles(TurnSocket(pose, TurnAbout(Vec3d::UnitZ(), 90.0)), 0.0, 90.0, 0.0));
    CHECK(SameAngles(TurnSocket(pose, TurnAbout(Vec3d::UnitZ(), -90.0)), 0.0, -90.0, 0.0));
    pose.rotation = Rotator<double>(0.0, 350.0, 0.0);
    CHECK(SameAngles(TurnSocket(pose, TurnAbout(Vec3d::UnitZ(), 90.0)), 0.0, 440.0, 0.0));
    pose.rotation = Rotator<double>(0.0, -720.0, 0.0);
    CHECK(SameAngles(TurnSocket(pose, TurnAbout(Vec3d::UnitZ(), -30.0)), 0.0, -750.0, 0.0));

    // yaw 90인 소켓을 메시 X축으로 돌리면 소켓에서는 앞뒤로 기운다.
    pose.rotation = Rotator<double>(0.0, 90.0, 0.0);
    const Quatd turn = TurnAbout(Vec3d::UnitX(), 30.0);
    const auto turned = TurnSocket(pose, turn);
    REQUIRE(turned.HasValue());
    const Vec3d expected = turn.RotateVector(Vec3d::UnitY());
    CHECK(turned.Value().ToQuaternion().GetAxisX().Equals(expected, AxisTolerance));
    CHECK(math::Abs(turned.Value().roll) <= AngleTolerance);
}

// Y축이 법선이고 Z축이 접선 쪽이다. 접선이 비스듬하면 법선에 수직인 쪽만 남는다.
TEST(SocketPose_RotationOnSurface) {
    struct Case {
        Vec3d normal;
        Vec3d tangent;
        Vec3d z;
    };

    const Case cases[] = {
        {{0.0, 0.0, 1.0}, {1.0, 0.0, 0.0}, {1.0, 0.0, 0.0}},
        {{0.0, 1.0, 0.0}, {0.0, 0.0, 1.0}, {0.0, 0.0, 1.0}},
        {{-3.0, 0.0, 0.0}, {5.0, 2.0, 0.0}, {0.0, 1.0, 0.0}},
        {{0.0, 0.0, -1.0}, {0.0, -1.0, 4.0}, {0.0, -1.0, 0.0}},
    };
    for (const Case& test : cases) {
        const auto rotation = SocketRotationOnSurface(test.normal, test.tangent);
        REQUIRE(rotation.HasValue());
        const Quatd turned = rotation.Value().ToQuaternion();
        CHECK(turned.GetAxisY().Equals(test.normal.NormalizedOr(Vec3d()), AxisTolerance));
        CHECK(turned.GetAxisZ().Equals(test.z, AxisTolerance));
        CHECK(turned.GetAxisX().Equals(Cross(turned.GetAxisY(), turned.GetAxisZ()), AxisTolerance));
    }
}

// 접선을 쓸 수 없어도 법선은 지킨다. 법선이 없으면 회전도 없다.
TEST(SocketPose_RotationOnSurfaceWithoutTangent) {
    const Vec3d normals[] = {{0.0, 0.0, 1.0}, {0.0, 0.0, -1.0}, {1.0, 0.0, 0.0}, {0.6, 0.0, 0.8}};
    for (const Vec3d& normal : normals) {
        for (const double scale : {0.0, 1.0, -2.0}) {
            const auto rotation = SocketRotationOnSurface(normal, normal * scale);
            REQUIRE(rotation.HasValue());
            CHECK(rotation.Value().ToQuaternion().GetAxisY().Equals(normal, AxisTolerance));
        }
    }

    CHECK(!SocketRotationOnSurface(Vec3d(), Vec3d::UnitX()).HasValue());
    const double nan = platform::PlatformMath::QuietNaN<double>();
    CHECK(!SocketRotationOnSurface(Vec3d(nan, 0.0, 0.0), Vec3d::UnitX()).HasValue());
}

} // namespace socket_pose_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
