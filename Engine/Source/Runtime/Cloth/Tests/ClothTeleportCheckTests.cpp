#include <Core/Math/MathUtility.h>
#include <Core/Math/Matrix4.h>
#include <Core/Math/Quaternion.h>
#include <TestSupport/Test.h>
#include <Cloth/ClothTeleportCheck.h>

// 천 teleport 판정 시험이다(Docs/Design/ClothSimulation 13.3.13절): 문턱 미리 계산, 거리·회전
// 경계(같음은 안 걸림), 모드가 None이 아니면 판정 안 함, override(음수 각도 켜짐), scale 있는 행렬.
using namespace rocks;

namespace cloth_teleport_check_tests_file {

namespace {

// z축으로 degrees만큼 돈 행렬이다(scale·이동 포함).
Mat4d TeleportTestTurn(double degrees, double scale, const Vec3d& origin) noexcept {
    const double radians = math::DegreesToRadians(degrees);
    Mat4d result = Mat4d::Identity();
    result.At(0, 0) = math::Cos(radians) * scale;
    result.At(0, 1) = math::Sin(radians) * scale;
    result.At(1, 0) = -math::Sin(radians) * scale;
    result.At(1, 1) = math::Cos(radians) * scale;
    result.At(2, 2) = scale;
    result.At(3, 0) = origin.x;
    result.At(3, 1) = origin.y;
    result.At(3, 2) = origin.z;
    return result;
}

} // namespace

TEST(ClothTeleportCheck_Thresholds) {
    CHECK(ClothTeleportDistanceSquared(300.0f) == 90000.0f);
    CHECK(ClothTeleportDistanceSquared(0.0f) == 0.0f);
    CHECK(ClothTeleportDistanceSquared(-5.0f) == 0.0f);
    CHECK(ClothTeleportCosine(0.0f) == 1.0f);
    CHECK(ClothTeleportCosine(-30.0f) == 1.0f);
    CHECK(ClothTeleportCosine(60.0f) == math::Cos(60.0f * (math::Pi<float> / 180.0f)));
}

TEST(ClothTeleportCheck_Distance) {
    const Mat4d before = Mat4d::Identity();
    ClothTeleportThresholds thresholds;
    thresholds.distanceSquared = ClothTeleportDistanceSquared(10.0f);
    const ClothTeleportOverride cvars;
    // 같음은 안 걸리고 넘으면 건다.
    CHECK(ClothCalculateTeleport(ClothTeleportMode::None, Mat4d::Translation(Vec3d(6.0, 8.0, 0.0)),
                                 before, thresholds, cvars) == ClothTeleportMode::None);
    CHECK(ClothCalculateTeleport(ClothTeleportMode::None, Mat4d::Translation(Vec3d(6.0, 8.0, 0.01)),
                                 before, thresholds, cvars) == ClothTeleportMode::TeleportAndReset);
    thresholds.resetAfterTeleport = false;
    CHECK(ClothCalculateTeleport(ClothTeleportMode::None, Mat4d::Translation(Vec3d(0.0, 0.0, 11.0)),
                                 before, thresholds, cvars) == ClothTeleportMode::Teleport);
    // 이미 모드가 있으면 판정하지 않는다.
    CHECK(ClothCalculateTeleport(ClothTeleportMode::Teleport,
                                 Mat4d::Translation(Vec3d(0.0, 0.0, 50.0)), before, thresholds,
                                 cvars) == ClothTeleportMode::Teleport);
    // 문턱 0은 끔이다.
    thresholds.distanceSquared = 0.0f;
    CHECK(ClothCalculateTeleport(ClothTeleportMode::None,
                                 Mat4d::Translation(Vec3d(0.0, 0.0, 1.0e6)), before, thresholds,
                                 cvars) == ClothTeleportMode::None);
}

TEST(ClothTeleportCheck_Rotation) {
    ClothTeleportThresholds thresholds;
    thresholds.cosine = ClothTeleportCosine(45.0f);
    const ClothTeleportOverride cvars;
    const Vec3d origin(0.0, 0.0, 0.0);
    // scale 2 행렬: 역행렬이 scale을 지워 회전만 본다.
    const Mat4d before = TeleportTestTurn(10.0, 2.0, origin);
    CHECK(ClothCalculateTeleport(ClothTeleportMode::None, TeleportTestTurn(40.0, 2.0, origin),
                                 before, thresholds, cvars) == ClothTeleportMode::None);
    CHECK(ClothCalculateTeleport(ClothTeleportMode::None, TeleportTestTurn(70.0, 2.0, origin),
                                 before, thresholds, cvars) == ClothTeleportMode::TeleportAndReset);
    // 같은 각도는 안 걸린다(cos이 같아 작지 않다): 문턱을 그 cos 값 자체로 둔다.
    const Mat4d same = TeleportTestTurn(60.0, 1.0, origin);
    const Mat4d relative = same * Mat4d::Identity();
    thresholds.cosine =
        (static_cast<float>(relative.At(0, 0) + relative.At(1, 1) + relative.At(2, 2)) - 1.0f) /
        2.0f;
    CHECK(ClothCalculateTeleport(ClothTeleportMode::None, same, Mat4d::Identity(), thresholds,
                                 cvars) == ClothTeleportMode::None);
    // cos 1은 끔이다.
    thresholds.cosine = 1.0f;
    CHECK(ClothCalculateTeleport(ClothTeleportMode::None, TeleportTestTurn(179.0, 1.0, origin),
                                 Mat4d::Identity(), thresholds, cvars) == ClothTeleportMode::None);
}

TEST(ClothTeleportCheck_Override) {
    ClothTeleportThresholds thresholds;
    thresholds.distanceSquared = ClothTeleportDistanceSquared(1000.0f);
    ClothTeleportOverride cvars;
    cvars.enabled = true;
    cvars.resetAfterTeleport = false;
    cvars.distance = 5.0f;
    // CVar 거리 문턱이 컴포넌트 문턱을 대신한다.
    CHECK(ClothCalculateTeleport(ClothTeleportMode::None, Mat4d::Translation(Vec3d(0.0, 6.0, 0.0)),
                                 Mat4d::Identity(), thresholds,
                                 cvars) == ClothTeleportMode::Teleport);
    // 음수 각도도 회전 판정을 켠다(cos(−170°) < 1 — UE 그대로).
    cvars.distance = 0.0f;
    cvars.rotationDegrees = -170.0f;
    const Vec3d origin(0.0, 0.0, 0.0);
    CHECK(ClothCalculateTeleport(ClothTeleportMode::None, TeleportTestTurn(175.0, 1.0, origin),
                                 Mat4d::Identity(), thresholds,
                                 cvars) == ClothTeleportMode::Teleport);
    CHECK(ClothCalculateTeleport(ClothTeleportMode::None, TeleportTestTurn(5.0, 1.0, origin),
                                 Mat4d::Identity(), thresholds, cvars) == ClothTeleportMode::None);
    // 0도는 cos 1이라 끔이다.
    cvars.rotationDegrees = 0.0f;
    CHECK(ClothCalculateTeleport(ClothTeleportMode::None, TeleportTestTurn(175.0, 1.0, origin),
                                 Mat4d::Identity(), thresholds, cvars) == ClothTeleportMode::None);
}

} // namespace cloth_teleport_check_tests_file
