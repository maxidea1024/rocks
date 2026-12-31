// 세계를 보지 않는 놓기 규칙의 시험(Docs/Design/Foliage 9.4절): 규칙마다 받는 값과 거절하는 값,
// 뽑은 값의 범위와 분포, 회전.
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <AssetRuntime/Tests/AssetTestSupport.h>
#include <Base/InitializerList.h>
#include <Base/NumericLimits.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Rotator.h>
#include <Foliage/FoliageTypeStaticMesh.h>
#include <FoliageTools/Placement/FoliageBrushSampling.h>
#include <FoliageTools/Placement/FoliagePlacementRules.h>
#include <FoliageTools/Placement/FoliageReapplyRules.h>
#include <FoliageTools/Placement/FoliageYaw.h>
#include <TestSupport/Test.h>

namespace rocks::test::foliage_placement_rules_tests_file {

namespace {

constexpr uint64 FoliageRulesSeed = 20261231;
constexpr float NotANumber = platform::PlatformMath::QuietNaN<float>();

// 난수로 뽑은 비율이 기대에서 벗어나도 되는 만큼이다. 10,000번에서 표준 편차의 여섯 배쯤이다.
constexpr int32 FoliageDraws = 10000;
constexpr double FoliageDrawTolerance = 0.03;

// 등록하지 않은 타입 객체다. 규칙은 값만 읽는다.
struct RulesRig {
    SystemAllocator allocator;
    FoliageTypeStaticMesh type{allocator};

    Optional<FoliagePlacementRules> Rules() noexcept {
        auto rules = FoliagePlacementRules::Capture(type);
        return rules ? Optional<FoliagePlacementRules>(Move(rules.Value())) : NullOpt;
    }
};

bool SameRotation(const Quaternion<float>& a, const Quaternion<float>& b) noexcept {
    return AngularDistance(a, b) < 1.0e-3f;
}

Quaternion<float> FromDegrees(float pitch, float yaw) noexcept {
    return Rotator<float>(pitch, yaw, 0.0f).ToQuaternion();
}

} // namespace

// 1보다 큰 수는 반올림하고, 1 이하는 그 확률로 하나를 놓는다.
TEST(FoliageTools_RulesDesiredCount) {
    RulesRig rig;
    rig.type.density = 100.0f;
    auto rules = rig.Rules();
    REQUIRE(rules);
    RandomStream random(FoliageRulesSeed);
    CHECK(rules->DesiredCount(1.0e6, 1.0, random) == 100);
    CHECK(rules->DesiredCount(1.0e6, 0.5, random) == 50);
    CHECK(rules->DesiredCount(1.24e4, 2.0, random) == 2);
    CHECK(rules->DesiredCount(1.26e4, 2.0, random) == 3);
    CHECK(rules->DesiredCount(0.0, 1.0, random) == 0);
    CHECK(rules->DesiredCount(-1.0e6, 1.0, random) == 0);
    CHECK(rules->DesiredCount(1.0e6, 0.0, random) == 0);
    CHECK(rules->DesiredCount(static_cast<double>(NotANumber), 1.0, random) == 0);
    CHECK(rules->DesiredCount(1.0e30, 1.0, random) == NumericLimits<uint32>::Max());

    // 기대하는 수가 0.25다.
    int32 placed = 0;
    for (int32 index = 0; index < FoliageDraws; ++index) {
        const uint32 count = rules->DesiredCount(2500.0, 1.0, random);
        CHECK(count <= 1);
        placed += static_cast<int32>(count);
    }

    CHECK(math::Abs(static_cast<double>(placed) / FoliageDraws - 0.25) < FoliageDrawTolerance);
}

TEST(FoliageTools_RulesRadiusFollowsMode) {
    RulesRig rig;
    rig.type.radius = 30.0f;
    rig.type.singleInstanceRadius = 80.0f;
    auto same = rig.Rules();
    REQUIRE(same);
    CHECK(same->Radius(false) == 30.0f && same->Radius(true) == 30.0f);
    rig.type.overrideSingleInstanceRadius = true;
    auto other = rig.Rules();
    REQUIRE(other);
    CHECK(other->Radius(false) == 30.0f && other->Radius(true) == 80.0f);
}

// 구간의 양 끝은 받고 바깥과 NaN은 받지 않는다.
TEST(FoliageTools_RulesHeightAndSlope) {
    RulesRig rig;
    rig.type.height = Interval<float>(-100.0f, 200.0f);
    rig.type.groundSlopeAngle = Interval<float>(10.0f, 45.0f);
    auto rules = rig.Rules();
    REQUIRE(rules);
    CHECK(rules->AcceptsHeight(-100.0) && rules->AcceptsHeight(200.0));
    CHECK(!rules->AcceptsHeight(-100.01) && !rules->AcceptsHeight(200.01));
    CHECK(!rules->AcceptsHeight(static_cast<double>(NotANumber)));

    const auto slope = [&](double degrees) noexcept {
        return rules->AcceptsSlope(math::Cos(math::DegreesToRadians(degrees)));
    };
    CHECK(slope(10.0) && slope(30.0) && slope(45.0));
    CHECK(!slope(9.5) && !slope(45.5) && !slope(90.0) && !slope(0.0));
    CHECK(!rules->AcceptsSlope(static_cast<double>(NotANumber)));
}

// 켠 채널만 보고, 켠 채널은 모두 지나야 한다. 문턱의 값은 뒤집어도 받는다.
TEST(FoliageTools_RulesVertexColor) {
    RulesRig rig;
    auto none = rig.Rules();
    REQUIRE(none);
    CHECK(!none->UsesVertexColor() && none->AcceptsVertexColor(Color(0, 0, 0, 0)));

    rig.type.vertexColorMasks.red.enabled = true;
    rig.type.vertexColorMasks.alpha.enabled = true;
    rig.type.vertexColorMasks.alpha.threshold = 0.25f;
    rig.type.vertexColorMasks.alpha.invert = true;
    auto rules = rig.Rules();
    REQUIRE(rules);
    // round(0.5 × 255) = 128, round(0.25 × 255) = 64다.
    CHECK(rules->UsesVertexColor());
    CHECK(rules->AcceptsVertexColor(Color(128, 0, 0, 64)));
    CHECK(!rules->AcceptsVertexColor(Color(127, 0, 0, 64)));
    CHECK(!rules->AcceptsVertexColor(Color(128, 0, 0, 65)));
    CHECK(rules->AcceptsVertexColor(Color(255, 9, 9, 0)));
}

TEST(FoliageTools_RulesLayerWeights) {
    RulesRig rig;
    REQUIRE(rig.type.terrainLayers.TryEmplaceBack(rig.allocator) &&
            rig.type.terrainLayers.TryEmplaceBack(rig.allocator) &&
            rig.type.terrainLayers[1].TryAssign(asset_test::FixedId(7), StringView()) &&
            rig.type.exclusionTerrainLayers.TryEmplaceBack(rig.allocator));
    auto rules = rig.Rules();
    REQUIRE(rules);
    // 빈 원소는 빠진다.
    REQUIRE(rules->InclusionLayers().Size() == 1);
    CHECK(rules->InclusionLayers()[0] == asset_test::FixedId(7));
    CHECK(rules->ExclusionLayers().IsEmpty());

    RandomStream random(FoliageRulesSeed);
    int32 accepted = 0;
    for (int32 index = 0; index < FoliageDraws; ++index) {
        CHECK(rules->AcceptsInclusionWeight(1.0f, random));
        CHECK(!rules->AcceptsInclusionWeight(0.49f, random));
        accepted += rules->AcceptsInclusionWeight(0.75f, random) ? 1 : 0;
    }

    // 문턱을 넘은 가중치는 그 비율만큼 받는다.
    CHECK(math::Abs(static_cast<double>(accepted) / FoliageDraws - 0.75) < FoliageDrawTolerance);

    // 문턱이 0이면 조금이라도 칠한 곳을 뺀다.
    CHECK(rules->AcceptsExclusionWeight(0.0f) && !rules->AcceptsExclusionWeight(0.004f));
    rig.type.minimumExclusionLayerWeight = 0.5f;
    auto half = rig.Rules();
    REQUIRE(half);
    CHECK(half->AcceptsExclusionWeight(0.49f) && !half->AcceptsExclusionWeight(0.5f));

    // 문턱이 0이어도 칠하지 않은 곳에는 놓지 않는다.
    rig.type.minimumLayerWeight = 0.0f;
    auto zero = rig.Rules();
    REQUIRE(zero);
    CHECK(!zero->AcceptsInclusionWeight(0.0f, random));
}

TEST(FoliageTools_RulesWeightBuckets) {
    CHECK(FoliagePlacementRules::WeightBucket(0.0f) == 0);
    CHECK(FoliagePlacementRules::WeightBucket(0.5f) == 5);
    CHECK(FoliagePlacementRules::WeightBucket(1.0f) == 9);
    CHECK(FoliagePlacementRules::WeightBucket(7.0f) == 9);
    CHECK(FoliagePlacementRules::WeightBucket(-1.0f) == 0);
    CHECK(FoliagePlacementRules::WeightBucket(NotANumber) == 0);

    CHECK(FoliagePlacementRules::BucketQuota(9, 100, 0, 1.0f) == 100);
    CHECK(FoliagePlacementRules::BucketQuota(9, 100, 40, 1.0f) == 60);
    CHECK(FoliagePlacementRules::BucketQuota(9, 100, 40, 0.5f) == 30);
    CHECK(FoliagePlacementRules::BucketQuota(0, 100, 0, 1.0f) == 10);
    CHECK(FoliagePlacementRules::BucketQuota(9, 100, 100, 1.0f) == 0);
    CHECK(FoliagePlacementRules::BucketQuota(9, 100, 400, 1.0f) == 0);
    CHECK(FoliagePlacementRules::BucketQuota(9, 100, 0, 0.0f) == 0);
    CHECK(FoliagePlacementRules::BucketQuota(9, 100, 0, NotANumber) == 0);
    CHECK(FoliagePlacementRules::BucketQuota(30, 100, 0, 3.0f) == 100);
}

// 묶인 축은 구간의 같은 비율에 있고, 묶이지 않은 축은 따로 움직인다. LockXZ는 UE에서 LockYZ로
// 새는 자리다.
TEST(FoliageTools_RulesScale) {
    RulesRig rig;
    rig.type.scaleX = Interval<float>(1.0f, 2.0f);
    rig.type.scaleY = Interval<float>(10.0f, 20.0f);
    rig.type.scaleZ = Interval<float>(100.0f, 200.0f);
    struct Case {
        FoliageScaling scaling;
        bool xy;
        bool xz;
        bool yz;
    };
    constexpr Case Cases[] = {{FoliageScaling::Free, false, false, false},
                              {FoliageScaling::LockXY, true, false, false},
                              {FoliageScaling::LockXZ, false, true, false},
                              {FoliageScaling::LockYZ, false, false, true}};
    for (const Case& item : Cases) {
        rig.type.scaling = item.scaling;
        auto rules = rig.Rules();
        REQUIRE(rules);
        RandomStream random(FoliageRulesSeed);
        bool xy = true;
        bool xz = true;
        bool yz = true;
        for (int32 index = 0; index < 32; ++index) {
            const Vector3<float> scale = rules->RandomScale(random);
            const float x = scale.x - 1.0f;
            const float y = scale.y / 10.0f - 1.0f;
            const float z = scale.z / 100.0f - 1.0f;
            CHECK(x >= 0.0f && x < 1.0f && y >= 0.0f && y < 1.0f && z >= 0.0f && z < 1.0f);
            xy = xy && math::Abs(x - y) < 1.0e-5f;
            xz = xz && math::Abs(x - z) < 1.0e-5f;
            yz = yz && math::Abs(y - z) < 1.0e-5f;
        }

        CHECK(xy == item.xy && xz == item.xz && yz == item.yz);
    }

    rig.type.scaling = FoliageScaling::Uniform;
    auto uniform = rig.Rules();
    REQUIRE(uniform);
    RandomStream random(FoliageRulesSeed);
    const Vector3<float> scale = uniform->RandomScale(random);
    CHECK(scale.x >= 1.0f && scale.x < 2.0f && scale.x == scale.y && scale.x == scale.z);
}

TEST(FoliageTools_RulesRotationAndOffset) {
    RulesRig rig;
    rig.type.zOffset = Interval<float>(-5.0f, 5.0f);
    rig.type.randomYaw = false;
    auto still = rig.Rules();
    REQUIRE(still);
    RandomStream random(FoliageRulesSeed);
    CHECK(SameRotation(still->RandomRotation(random), Quaternion<float>::Identity()));
    CHECK(!still->UsesRandomYaw() && still->AlignsToNormal());

    rig.type.randomPitchAngle = 20.0f;
    rig.type.randomYaw = true;
    auto turned = rig.Rules();
    REQUIRE(turned);
    double low = 0.0;
    double high = 0.0;
    for (int32 index = 0; index < 256; ++index) {
        auto rotator = Rotator<float>::TryFromQuaternion(turned->RandomRotation(random));
        REQUIRE(rotator);
        CHECK(rotator.Value().pitch > -0.01f && rotator.Value().pitch < 20.01f);
        low = math::Min(low, static_cast<double>(rotator.Value().yaw));
        high = math::Max(high, static_cast<double>(rotator.Value().yaw));
        const float offset = turned->RandomZOffset(random);
        CHECK(offset >= -5.0f && offset < 5.0f);
    }

    // yaw가 한 바퀴에 고루 있다.
    CHECK(low < -150.0 && high > 150.0);
}

// 위쪽 축이 법선을 향하고, 임의 yaw가 없으면 +X가 내리막을 본다. 끝 각을 넘으면 거기서 멈춘다.
TEST(FoliageTools_RulesAlignToNormal) {
    RulesRig rig;
    auto rules = rig.Rules();
    REQUIRE(rules);
    const Quaternion<float> flat = Quaternion<float>::Identity();
    CHECK(SameRotation(rules->AlignedRotation(flat, Vec3d(0.0, 0.0, 1.0)), flat));

    // +X 쪽으로 30.5도 기운 비탈이다. 법선은 +X로 눕고 내리막도 +X다.
    const double angle = math::DegreesToRadians(30.5);
    const Vec3d normal(math::Sin(angle), 0.0, math::Cos(angle));
    const Quaternion<float> aligned = rules->AlignedRotation(flat, normal);
    const Vector3<float> up = aligned.RotateVector(Vector3<float>(0.0f, 0.0f, 1.0f));
    CHECK(math::Abs(static_cast<double>(up.x) - normal.x) < 1.0e-4);
    CHECK(math::Abs(static_cast<double>(up.z) - normal.z) < 1.0e-4);
    const Vector3<float> front = aligned.RotateVector(Vector3<float>(1.0f, 0.0f, 0.0f));
    CHECK(front.x > 0.0f && front.z < 0.0f);

    // UE는 끝 각의 소수를 버려 10도가 된다.
    rig.type.alignMaxAngle = 10.5f;
    auto limited = rig.Rules();
    REQUIRE(limited);
    const Vector3<float> tilted =
        limited->AlignedRotation(flat, normal).RotateVector(Vector3<float>(0.0f, 0.0f, 1.0f));
    CHECK(math::Abs(tilted.z - math::Cos(math::DegreesToRadians(10.5f))) < 1.0e-4f);
}

// yaw만 바뀌고 기울기는 그대로다. pitch가 90도를 넘어도 뒤집히지 않는다.
TEST(FoliageTools_YawKeepsTilt) {
    for (const float pitch : {0.0f, 20.0f, 89.0f, 120.0f, 200.0f, 300.0f}) {
        const Quaternion<float> turned = WithFoliageYaw(FromDegrees(pitch, 30.0f), 75.0f);
        CHECK(SameRotation(turned, FromDegrees(pitch, 75.0f)));
        CHECK(SameRotation(WithFoliageYaw(turned, 0.0f), FromDegrees(pitch, 0.0f)));
    }

    // 정확히 뒤집힌 회전도 단위 회전을 준다.
    const Quaternion<float> flipped = WithFoliageYaw(Quaternion<float>(1.0f, 0.0f, 0.0f, 0.0f), 10);
    CHECK(math::Abs(flipped.LengthSquared() - 1.0f) < 1.0e-5f);
}

// pitch만 바뀌고 yaw는 그대로다.
TEST(FoliageTools_PitchKeepsYaw) {
    for (const float yaw : {0.0f, 30.0f, 179.0f, -120.0f}) {
        const Quaternion<float> tilted = WithFoliagePitch(FromDegrees(20.0f, yaw), 5.0f);
        CHECK(SameRotation(tilted, FromDegrees(5.0f, yaw)));
        CHECK(SameRotation(WithFoliagePitch(tilted, 120.0f), FromDegrees(120.0f, yaw)));
        // 120도에서 돌아와도 yaw가 뒤집히지 않는다.
        CHECK(
            SameRotation(WithFoliagePitch(FromDegrees(120.0f, yaw), 0.0f), FromDegrees(0.0f, yaw)));
    }
}

// 면을 어떻게 나눠도 합의 평균이 같다.
TEST(FoliageTools_RulesPieceCountIsUnbiased) {
    RulesRig rig;
    rig.type.density = 1400.0f;
    auto rules = rig.Rules();
    REQUIRE(rules);
    RandomStream random(5);
    constexpr int32 Pieces = 10000;
    for (const double area : {1000.0, 250.0}) {
        uint64 sum = 0;
        for (int32 index = 0; index < Pieces; ++index) {
            const uint32 count = rules->PieceCount(area, 1.0, random);
            CHECK(count == static_cast<uint32>(area * 0.0014) ||
                  count == static_cast<uint32>(area * 0.0014) + 1);
            sum += count;
        }

        CHECK(math::Abs(static_cast<double>(sum) - area * 0.0014 * Pieces) < 250.0);
    }

    CHECK(rules->PieceCount(-1.0, 1.0, random) == 0 && rules->ExpectedCount(1.0e6, -1.0) == 0.0);
    CHECK(rules->ExpectedCount(1.0e6, 0.5) == 700.0);
}

// 묶인 크기 축은 하나만 켜도 함께 다시 뽑고, 충돌은 충돌을 보는 종류에서만 켜진다.
TEST(FoliageTools_ReapplyRulesFollowTheType) {
    RulesRig rig;
    FoliageType& type = rig.type;
    CHECK(!FoliageReapplyRules::Of(type).ChangesInstances());
    type.reapplyScaleY = true;
    CHECK(!FoliageReapplyRules::Of(type).scaleY);
    type.reapplyScaling = true;
    struct Expected {
        FoliageScaling scaling;
        bool x;
        bool z;
    };
    for (const Expected& expected : {Expected{FoliageScaling::Free, false, false},
                                     Expected{FoliageScaling::LockXY, true, false},
                                     Expected{FoliageScaling::LockXZ, false, false},
                                     Expected{FoliageScaling::LockYZ, false, true},
                                     Expected{FoliageScaling::Uniform, true, true}}) {
        type.scaling = expected.scaling;
        const FoliageReapplyRules rules = FoliageReapplyRules::Of(type);
        CHECK(rules.scaleY && rules.scaleX == expected.x && rules.scaleZ == expected.z);
        CHECK(rules.ChangesInstances());
    }

    type.reapplyScaling = false;
    type.reapplyCollisionWithWorld = true;
    CHECK(!FoliageReapplyRules::Of(type).ChangesInstances());
    type.collisionWithWorld = true;
    CHECK(FoliageReapplyRules::Of(type).collision);
}

// 선분의 가운데는 붓의 원 안에 고르게 있고, 선분은 법선을 따라 구를 뚫는다.
TEST(FoliageTools_BrushSegments) {
    const Vec3d center(1000.0, -500.0, 30.0);
    auto normal = Vec3d(0.3, -0.2, 0.9).TryNormalize();
    REQUIRE(normal);
    constexpr double Radius = 250.0;
    RandomStream random(FoliageRulesSeed);
    int32 inner = 0;
    for (int32 index = 0; index < FoliageDraws; ++index) {
        const FoliageTraceSegment segment =
            RandomSegmentInBrush(center, normal.Value(), Radius, random);
        const Vec3d middle = (segment.start + segment.end) * 0.5 - center;
        const Vec3d half = (segment.start - segment.end) * 0.5;
        const double depth = Dot(half, normal.Value());
        CHECK(math::Abs(Dot(middle, normal.Value())) < 1.0e-6);
        CHECK(middle.Length() < Radius);
        CHECK(math::Abs(half.Length() - depth) < 1.0e-6);
        CHECK(depth >= Radius * math::Sqrt(0.001) - 1.0e-6 && depth <= Radius + 1.0e-6);
        inner += middle.Length() < Radius * 0.5 ? 1 : 0;
    }

    // 반지름의 반 안은 넓이의 1/4이다.
    CHECK(math::Abs(static_cast<double>(inner) / FoliageDraws - 0.25) < FoliageDrawTolerance);
}

TEST(FoliageTools_RulesRejectBadType) {
    RulesRig rig;
    CHECK(rig.Rules());
    rig.type.scaleX = Interval<float>(2.0f, 1.0f);
    auto rejected = FoliagePlacementRules::Capture(rig.type);
    CHECK(!rejected && rejected.Error() == ErrorCode::InvalidArgument);
}

} // namespace rocks::test::foliage_placement_rules_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
