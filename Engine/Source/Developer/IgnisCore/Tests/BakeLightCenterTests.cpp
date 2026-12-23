// 정적 그림자가 쓰는 광원의 대표점과 비추는 범위의
// 시험(Docs/Design/Ignis 14.11.3·14.11.6·14.11.12절): 선분과 사각형의 점을 손으로 구한 값과
// 비교하고, 범위의 경계 양쪽을 본다.
#include <Core/Math/MathUtility.h>
#include <IgnisCore/Estimate/BakeLightCenter.h>
#include <IgnisCore/Estimate/BakeLightReach.h>
#include <TestSupport/Test.h>
#include <math.h>

namespace rocks::ignis::test::bake_light_center_tests_file {

namespace {

constexpr double Tolerance = 1.0e-4;

bool IsNear(const BakeLightTarget& target, const Vec3d& expected) noexcept {
    return !target.isDirection && (target.value - expected).Length() <= Tolerance;
}

BakeLight MakeLight(BakeLightType type) noexcept {
    BakeLight light;
    light.type = type;
    light.position = Vec3(0.0f, 0.0f, 100.0f);
    light.direction = -Vec3::UnitZ();
    light.tangent = Vec3::UnitY();
    light.attenuationRadius = 200.0f;
    return light;
}

BakeLightTarget CenterFrom(const BakeLight& light, const Vec3& point,
                           const Vec3& normal = Vec3::UnitZ()) noexcept {
    return BakeLightCenter(MakeBakeLightEmitter(light), point, normal);
}

bool Reaches(const BakeLight& light, const Vec3& point) noexcept {
    return DoesBakeLightReach(MakeBakeLightEmitter(light), point);
}

} // namespace

TEST(BakeLightCenter_LightsWithoutSize) {
    const BakeLight sun = MakeLight(BakeLightType::Directional);
    const BakeLightTarget toSun = CenterFrom(sun, Vec3(10.0f, 20.0f, 30.0f));
    CHECK(toSun.isDirection);
    CHECK((toSun.value - Vec3d::UnitZ()).Length() <= Tolerance);
    const BakeLightType types[] = {BakeLightType::Point, BakeLightType::Spot};
    for (const BakeLightType type : types) {
        CHECK(IsNear(CenterFrom(MakeLight(type), Vec3(30.0f, 0.0f, 0.0f)), Vec3d(0, 0, 100)));
    }
}

TEST(BakeLightCenter_LineUsesNearestPointAboveSurface) {
    // 바닥과 나란한 선분은 반구로 자르지 않는다.
    BakeLight light = MakeLight(BakeLightType::Point);
    light.sourceLength = 40.0f;
    CHECK(IsNear(CenterFrom(light, Vec3(5.0f, 10.0f, 0.0f)), Vec3d(0, 10, 100)));
    CHECK(IsNear(CenterFrom(light, Vec3(5.0f, -50.0f, 0.0f)), Vec3d(0, -20, 100)));

    // 수직 선분은 z = −10에서 30까지다. 기울어진 면 아래쪽은 잘려, 가장 가까운 z = 0 대신 면과
    // 만나는 3.75다. 선분의 방향을 뒤집어도 같다.
    light.position = Vec3(0.0f, 0.0f, 10.0f);
    light.direction = Vec3::UnitX();
    const Vec3 point(5.0f, 0.0f, 0.0f);
    const Vec3 tilted(0.6f, 0.0f, 0.8f);
    const float directions[] = {1.0f, -1.0f};
    for (const float direction : directions) {
        light.tangent = Vec3::UnitZ() * direction;
        CHECK(IsNear(CenterFrom(light, point), Vec3d(0, 0, 0)));
        CHECK(IsNear(CenterFrom(light, point, tilted), Vec3d(0, 0, 3.75)));
    }

    // 선분 전체가 면 아래면 가장 높은 끝이다.
    light.position = Vec3(0.0f, 0.0f, -100.0f);
    CHECK(IsNear(CenterFrom(light, point), Vec3d(0, 0, -80)));
}

TEST(BakeLightCenter_RectUsesBisector) {
    BakeLight light = MakeLight(BakeLightType::Rect);
    light.sourceWidth = 40.0f;
    light.sourceHeight = 20.0f;
    CHECK(IsNear(CenterFrom(light, Vec3()), Vec3d(0, 0, 100)));

    // (30, 0, 0)에서 가까운 변까지 10 / 100, 먼 변까지 50 / 100인 두 방향의 이등분선이다.
    const double middle = 0.5 * (atan(0.1) + atan(0.5));
    const Vec3d expected(30.0 - 100.0 * tan(middle), 0.0, 100.0);
    CHECK(IsNear(CenterFrom(light, Vec3(30.0f, 0.0f, 0.0f)), expected));

    // 광원 면 위의 점과 뒤쪽 점은 만나는 점이 없다.
    CHECK(IsNear(CenterFrom(light, Vec3(80.0f, 0.0f, 100.0f)), Vec3d(0, 0, 100)));
    CHECK(IsNear(CenterFrom(light, Vec3(30.0f, 0.0f, 150.0f)), Vec3d(0, 0, 100)));
}

TEST(BakeLightReach_StopsAtTheBounds) {
    CHECK(Reaches(MakeLight(BakeLightType::Directional), Vec3(1.0e6f, 0.0f, 0.0f)));
    const BakeLight point = MakeLight(BakeLightType::Point);
    CHECK(Reaches(point, Vec3(0.0f, 0.0f, -99.0f)));
    CHECK(Reaches(point, Vec3(0.0f, 0.0f, 299.0f)));
    CHECK(!Reaches(point, Vec3(0.0f, 0.0f, -101.0f)));

    // 바깥 각 45도라 100 cm 아래에서 반지름 100 cm까지다.
    BakeLight spot = MakeLight(BakeLightType::Spot);
    spot.outerConeAngle = 45.0f;
    CHECK(Reaches(spot, Vec3(99.0f, 0.0f, 0.0f)));
    CHECK(!Reaches(spot, Vec3(101.0f, 0.0f, 0.0f)));
    CHECK(!Reaches(spot, Vec3(0.0f, 0.0f, 150.0f)));

    BakeLight rect = MakeLight(BakeLightType::Rect);
    rect.sourceWidth = 40.0f;
    rect.sourceHeight = 40.0f;
    CHECK(Reaches(rect, Vec3(100.0f, 0.0f, 99.0f)));
    CHECK(!Reaches(rect, Vec3(100.0f, 0.0f, 101.0f)));
    CHECK(!Reaches(rect, Vec3(0.0f, 0.0f, -101.0f)));
}

} // namespace rocks::ignis::test::bake_light_center_tests_file
