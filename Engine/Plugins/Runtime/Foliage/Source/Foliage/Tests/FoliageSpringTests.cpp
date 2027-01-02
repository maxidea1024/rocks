// 닿으면 휘는 식생의 스프링 시험(Docs/Design/Foliage 14.7절): UE 식과의 대조, 방향, 프레임 속도,
// 상한, 잠, 잘못된 입력.
#include <Base/InitializerList.h>
#include <Core/Math/MathUtility.h>
#include <Foliage/Interactive/FoliageSpring.h>
#include <TestSupport/Test.h>

namespace rocks::test::foliage_spring_tests_file {

namespace {

constexpr double PlantRadius = 60.0;
constexpr double WalkerRadius = 42.0;
constexpr double Frame = 1.0 / 60.0;

// UE AInteractiveFoliageActor::Tick이 액터 하나에서 얻는 힘이다(식생의 중심이 원점).
Vec2d ReferenceForce(const Vec2d& entry, const Vec2d& toucher, double scale) noexcept {
    const Vec2d opposite = -entry;
    const Vec2d line = entry - opposite;
    const Vec2d from = toucher - opposite;
    const Vec2d projected =
        line * ((from.x * line.x + from.y * line.y) / line.LengthSquared()) + opposite;
    const Vec2d furthest = projected + line * (WalkerRadius / line.Length());
    const Vec2d gap = opposite - furthest;
    return -(gap - gap * (2.0 * (WalkerRadius + PlantRadius) / gap.Length())) * scale;
}

bool IsNear(const Vec2d& a, const Vec2d& b, double tolerance) noexcept {
    return (a - b).Length() <= tolerance;
}

// 닿는 것 없이 seconds 동안 둔다.
void Swing(FoliageSpring& spring, const FoliageSpringSettings& settings, double seconds,
           double frame) noexcept {
    const int32 frames = static_cast<int32>(math::Round(seconds / frame));
    for (int32 at = 0; at < frames; ++at) {
        spring.Advance(settings, Vec2d::Zero(), frame);
    }
}

} // namespace

TEST(Foliage_SpringTouchMatchesUnreal) {
    FoliageSpringSettings settings;
    settings.maxTouchImpulse = 1.0e9f;
    for (const Vec2d& way : {Vec2d(1.0, 0.0), Vec2d(-0.6, 0.8), Vec2d(0.28, -0.96)}) {
        const Vec2d side(-way.y, way.x);
        for (const double along : {100.0, 60.0, 5.0, -5.0, -60.0, -100.0}) {
            const Vec2d offset = way * along + side * 12.0;
            const Vec2d expected =
                ReferenceForce(way * PlantRadius, offset, settings.touchImpulseScale);
            CHECK(
                IsNear(FoliageSpring::TouchForce(settings, way, PlantRadius, offset, WalkerRadius),
                       expected, 1.0e-9));
            // 지나가는 내내 들어온 쪽의 반대로 민다.
            CHECK(expected.x * way.x + expected.y * way.y < 0.0);
        }

        CHECK(FoliageSpring::TouchForce(settings, way, PlantRadius, way * 103.0, WalkerRadius) ==
              Vec2d::Zero());
    }
}

TEST(Foliage_SpringTouchLimitKeepsDirection) {
    const FoliageSpringSettings settings;
    const Vec2d way(-0.6, 0.8);
    const Vec2d force =
        FoliageSpring::TouchForce(settings, way, PlantRadius, -way * 90.0, WalkerRadius);
    CHECK(IsNear(force, -way * 1000.0, 1.0e-9));
}

TEST(Foliage_SpringTouchDirection) {
    CHECK(FoliageSpring::TouchDirection(Vec2d(0.0, 90.0), Vec2d(300.0, 0.0)) == Vec2d::UnitY());
    // 가운데에서 닿으면 온 쪽, 서 있으면 +X다.
    CHECK(FoliageSpring::TouchDirection(Vec2d::Zero(), Vec2d(0.0, 300.0)) == -Vec2d::UnitY());
    CHECK(FoliageSpring::TouchDirection(Vec2d::Zero(), Vec2d::Zero()) == Vec2d::UnitX());
}

TEST(Foliage_SpringLeansAwayAndReturns) {
    const FoliageSpringSettings settings;
    const Vec2d way(0.6, 0.8);
    FoliageSpring spring;
    // 한쪽에서 들어와 반대쪽으로 지나간다.
    for (double along = 102.0; along > -102.0; along -= 300.0 * Frame) {
        spring.Advance(
            settings,
            FoliageSpring::TouchForce(settings, way, PlantRadius, way * along, WalkerRadius),
            Frame);
        const Vec2d place = spring.Position();
        CHECK(place.x * way.x + place.y * way.y <= 0.0);
        CHECK(math::Abs(place.x * way.y - place.y * way.x) < 1.0e-9);
    }

    CHECK(spring.Position().Length() > 20.0 && !spring.IsResting());
    Swing(spring, settings, 20.0, Frame);
    CHECK(spring.IsResting());
    spring.Rest();
    CHECK(spring.Position() == Vec2d::Zero() && spring.Velocity() == Vec2d::Zero());
    const Vec4 rest = spring.Bend();
    CHECK(rest.x == 0.0f && rest.y == 0.0f && rest.z == 1.0f && rest.w == 0.0f);
}

TEST(Foliage_SpringBendLeansTowardPosition) {
    const FoliageSpringSettings settings;
    FoliageSpring spring;
    REQUIRE(spring.ApplyDamage(settings, Vec2d(3.0, 4.0), 100.0));
    Swing(spring, settings, 0.1, Frame);
    const Vec4 bend = spring.Bend();
    CHECK(math::IsNearlyEqual(bend.x * bend.x + bend.y * bend.y, 1.0f, 1.0e-5f));
    CHECK(bend.z == 0.0f && bend.w < 0.0f);
    // 위를 향한 벡터를 축(x, y, 0)으로 w바퀴 돌린 수평 성분이다.
    const Vec2d tip =
        Vec2d(bend.y, -bend.x) * math::Sin(static_cast<double>(bend.w) * 2.0 * math::Pi<double>);
    CHECK(IsNear(tip, spring.Position() / FoliageSpring::BendHeight, 1.0e-5));
}

TEST(Foliage_SpringFrameRateDoesNotMatter) {
    const FoliageSpringSettings settings;
    double reference = 0.0;
    for (const double frame : {1.0 / 480.0, 1.0 / 144.0, 1.0 / 60.0, 1.0 / 30.0, 1.0 / 10.0}) {
        FoliageSpring spring;
        REQUIRE(spring.ApplyDamage(settings, Vec2d::UnitX(), 200.0));
        Swing(spring, settings, 0.2, frame);
        const double place = spring.Position().x;
        if (reference == 0.0) {
            reference = place;
        }

        CHECK(place > 5.0 && math::Abs(place - reference) < reference * 0.08);
    }
}

TEST(Foliage_SpringStaysFinite) {
    const FoliageSpringSettings settings;
    FoliageSpring spring;
    for (int32 hit = 0; hit < 200; ++hit) {
        REQUIRE(spring.ApplyDamage(settings, Vec2d(1.0, 1.0), 1.0e30));
        spring.Advance(settings, Vec2d(-5.0e4, 0.0), 3.0);
        CHECK(spring.Velocity().Length() <= FoliageSpring::MaxSpeed * 1.000001);
        const Vec4 bend = spring.Bend();
        CHECK(math::IsFinite(bend.x) && math::IsFinite(bend.y) && bend.w > -0.25f &&
              bend.w <= 0.0f);
    }

    CHECK(spring.Position().Length() < 1000.0);
    Swing(spring, settings, 30.0, Frame);
    CHECK(spring.IsResting());
}

TEST(Foliage_SpringHeavyDampingStops) {
    FoliageSpringSettings settings;
    settings.damping = 5000.0f;
    FoliageSpring spring;
    REQUIRE(spring.ApplyDamage(settings, Vec2d::UnitX(), 200.0));
    Swing(spring, settings, 1.0, Frame);
    CHECK(spring.Velocity().Length() < 1.0 && spring.Position().Length() < 2.0);
}

TEST(Foliage_SpringRefusesBadInput) {
    const FoliageSpringSettings settings;
    const double nan = platform::PlatformMath::QuietNaN<double>();
    FoliageSpring spring;
    CHECK(spring.ApplyDamage(settings, Vec2d(nan, 0.0), 1.0).Error() == ErrorCode::InvalidArgument);
    CHECK(spring.ApplyDamage(settings, Vec2d::UnitX(), nan).Error() == ErrorCode::InvalidArgument);
    CHECK(spring.ApplyDamage(settings, Vec2d::UnitX(), -1.0).Error() == ErrorCode::InvalidArgument);
    // 바로 위에서 맞으면 수평으로 미는 힘이 없다.
    CHECK(spring.ApplyDamage(settings, Vec2d::Zero(), 100.0).IsOk());
    spring.Advance(settings, Vec2d(nan, 0.0), Frame);
    spring.Advance(settings, Vec2d(100.0, 0.0), 0.0);
    spring.Advance(settings, Vec2d(100.0, 0.0), nan);
    CHECK(spring.Position() == Vec2d::Zero() && spring.Velocity() == Vec2d::Zero());
    FoliageSpringSettings bad;
    CHECK(FoliageSpringSettings::Validate(bad).IsOk());
    bad.damping = -1.0f;
    CHECK(FoliageSpringSettings::Validate(bad).Error() == ErrorCode::InvalidArgument);
    bad.damping = platform::PlatformMath::Infinity<float>();
    CHECK(FoliageSpringSettings::Validate(bad).Error() == ErrorCode::InvalidArgument);
}

} // namespace rocks::test::foliage_spring_tests_file
