// Gravity, Slope, Rotate Branches 계산의 시험이다(Docs/Design/Foliage 15.4절, 15.6절).
#include "PlantEditTestSupport.h"

#include <Base/InitializerList.h>
#include <Platform/PlatformMath.h>

namespace rocks::test::plant_bending_file {

namespace {

using namespace rocks::plant;
using namespace plant_skeleton;

Vec3 DirectionBetween(const PlantSkeleton& skeleton, uint32 from, uint32 to) noexcept {
    return (skeleton.points[to].position - skeleton.points[from].position)
        .NormalizedOr(Vec3::Zero());
}

// 굵기 2와 1인 두 점의 옆으로 누운 줄기다. 끝이 가장 가늘어 온전히 휜다.
void BuildLyingStem(PlantSkeleton& skeleton) noexcept {
    const uint32 points[] = {AddPoint(skeleton, Vec3(0.0f, 0.0f, 0.0f), 2.0f, 0.0f),
                             AddPoint(skeleton, Vec3(100.0f, 0.0f, 0.0f), 1.0f, 100.0f)};
    AddBranch(skeleton, 1, 0, 1, 1, points);
}

} // namespace

TEST(PlantGravity_BendsByTheBlendOfTheDirections) {
    PlantSkeleton skeleton(TestAllocator());
    BuildLyingStem(skeleton);
    PlantGravitySettings settings;
    settings.gravity = 5.0f;
    REQUIRE(Edit(&BendPlantByGravity, settings, skeleton));
    // 누운 방향과 아래를 반씩 섞으면 45도다.
    const float side = 100.0f / math::Sqrt(2.0f);
    CHECK(IsNear(skeleton.points[1].position, Vec3(side, 0.0f, -side), 0.01f));
    CHECK(skeleton.points[0].position == Vec3::Zero());
}

TEST(PlantGravity_UsesTheUnitOfTheDirection) {
    PlantSkeleton skeleton(TestAllocator());
    BuildLyingStem(skeleton);
    PlantGravitySettings settings;
    settings.gravity = 5.0f;
    settings.direction = Vec3(0.0f, 0.0f, 20.0f);
    REQUIRE(Edit(&BendPlantByGravity, settings, skeleton));
    const float side = 100.0f / math::Sqrt(2.0f);
    CHECK(IsNear(skeleton.points[1].position, Vec3(side, 0.0f, side), 0.01f));

    settings.direction = Vec3::Zero();
    PlantSkeleton still(TestAllocator());
    BuildLyingStem(still);
    REQUIRE(Edit(&BendPlantByGravity, settings, still));
    CHECK(still.points[1].position == Vec3(100.0f, 0.0f, 0.0f));
}

TEST(PlantGravity_ThickestPointStaysAndChildrenFollow) {
    PlantSkeleton before(TestAllocator());
    BuildSmallPlant(before);
    PlantSkeleton skeleton(TestAllocator());
    REQUIRE(skeleton.CopyFrom(before));
    PlantGravitySettings settings;
    settings.gravity = 3.0f;
    settings.direction = Vec3(1.0f, 0.0f, 0.0f);
    REQUIRE(Edit(&BendPlantByGravity, settings, skeleton));
    CHECK(KeepsSegmentLengths(before, skeleton));
    CHECK(skeleton.points[0].position == before.points[0].position);
    CHECK(skeleton.points[3].position.x > 1.0f);
    // 점 2에 붙은 가지도 줄기와 함께 기운다.
    CHECK(skeleton.points[6].position.x > 1.0f);
}

TEST(PlantGravity_ZeroStrengthChangesNothing) {
    PlantSkeleton before(TestAllocator());
    BuildSmallPlant(before);
    PlantSkeleton skeleton(TestAllocator());
    REQUIRE(skeleton.CopyFrom(before));
    REQUIRE(Edit(&BendPlantByGravity, PlantGravitySettings(), skeleton));
    CHECK(IsSameSkeleton(before, skeleton));
}

TEST(PlantGravity_OppositeAndZeroSegmentsStayFinite) {
    PlantSkeleton skeleton(TestAllocator());
    const uint32 points[] = {AddPoint(skeleton, Vec3(0.0f, 0.0f, 0.0f), 2.0f),
                             AddPoint(skeleton, Vec3(0.0f, 0.0f, 50.0f), 1.0f),
                             AddPoint(skeleton, Vec3(0.0f, 0.0f, 50.0f), 1.0f),
                             AddPoint(skeleton, Vec3(0.0f, 0.0f, 90.0f), 1.0f)};
    AddBranch(skeleton, 1, 0, 1, 1, points);
    PlantGravitySettings settings;
    // 위로 선 마디와 아래를 반씩 섞으면 방향이 없다.
    settings.gravity = 5.0f;
    REQUIRE(Edit(&BendPlantByGravity, settings, skeleton));
    CHECK(skeleton.points[2].position == skeleton.points[1].position);
    settings.gravity = 10.0f;
    REQUIRE(Edit(&BendPlantByGravity, settings, skeleton));
}

TEST(PlantGravity_BranchOnTheFirstPointOfItsParentBends) {
    PlantSkeleton skeleton(TestAllocator());
    BuildSmallPlant(skeleton);
    // 번호 4를 번호 2의 첫 점에 붙인다.
    skeleton.branchPoints[9] = 1;
    const Vec3 before = skeleton.points[7].position;
    PlantGravitySettings settings;
    settings.gravity = 5.0f;
    REQUIRE(Edit(&BendPlantByGravity, settings, skeleton));
    CHECK(skeleton.points[7].position.z < before.z - 1.0f);
}

TEST(PlantGravity_PhototropicFollowsTheLight) {
    PlantSkeleton skeleton(TestAllocator());
    BuildLyingStem(skeleton);
    PlantGravitySettings settings;
    settings.mode = PlantBendMode::Phototropic;
    settings.gravity = 5.0f;
    auto missing = Edit(&BendPlantByGravity, settings, skeleton);
    REQUIRE(!missing);
    CHECK(missing.Error() == ErrorCode::NotReady);

    REQUIRE(skeleton.growth.TryResize(2));
    skeleton.growth[1].directions.lightOptimal = Vec3(0.0f, 2.0f, 0.0f);
    skeleton.growth[1].directions.apical = Vec3(1.0f, 0.0f, 0.0f);
    REQUIRE(Edit(&BendPlantByGravity, settings, skeleton));
    const float side = 1.0f / math::Sqrt(2.0f);
    CHECK(IsNear(skeleton.points[1].position, Vec3(side, side, 0.0f) * 100.0f, 0.01f));
    CHECK(IsNear(skeleton.growth[1].directions.apical, Vec3(side, side, 0.0f)));
    CHECK(skeleton.growth[1].directions.lightOptimal == Vec3(0.0f, 2.0f, 0.0f));
}

TEST(PlantSlope_TiltsTheBaseAndKeepsTheTipUpright) {
    PlantSkeleton before(TestAllocator());
    BuildSmallPlant(before);
    PlantSkeleton skeleton(TestAllocator());
    REQUIRE(skeleton.CopyFrom(before));
    PlantSlopeSettings settings;
    settings.slopeAngle = 30.0f;
    settings.bendStrength = 1.0f;
    REQUIRE(Edit(&TiltPlantOnSlope, settings, skeleton));
    CHECK(KeepsSegmentLengths(before, skeleton));
    // 가장 먼 점은 높이 300의 끝이다. 높이 100의 점은 2/3인 20도, 끝의 마디는 0도다.
    const float angle = math::DegreesToRadians(20.0f);
    CHECK(IsNear(
        skeleton.points[1].position,
        Vec3(platform::PlatformMath::Sin(angle), 0.0f, platform::PlatformMath::Cos(angle)) * 100.0f,
        0.01f));
    CHECK(IsNear(DirectionBetween(skeleton, 2, 3), Vec3::Up()));
}

TEST(PlantSlope_DirectionOnlyTurnsTheTilt) {
    PlantSkeleton before(TestAllocator());
    BuildSmallPlant(before);
    PlantSkeleton skeleton(TestAllocator());
    REQUIRE(skeleton.CopyFrom(before));
    PlantSlopeSettings settings;
    settings.slopeDirection = 90.0f;
    REQUIRE(Edit(&TiltPlantOnSlope, settings, skeleton));
    CHECK(IsSameSkeleton(before, skeleton));

    settings.slopeAngle = 20.0f;
    settings.bendStrength = 0.0f;
    REQUIRE(Edit(&TiltPlantOnSlope, settings, skeleton));
    CHECK(IsNear(skeleton.points[3].position.x, 0.0f));
    CHECK(skeleton.points[3].position.y > 10.0f);
}

TEST(PlantSlope_PivotMovesOrKeepsTheBase) {
    PlantSkeleton skeleton(TestAllocator());
    const uint32 points[] = {AddPoint(skeleton, Vec3(100.0f, 0.0f, 0.0f), 1.0f, 0.0f),
                             AddPoint(skeleton, Vec3(100.0f, 0.0f, 50.0f), 1.0f, 50.0f)};
    AddBranch(skeleton, 1, 0, 1, 1, points);
    PlantSkeleton around(TestAllocator());
    REQUIRE(around.CopyFrom(skeleton));
    PlantSlopeSettings settings;
    settings.slopeAngle = 90.0f;
    REQUIRE(Edit(&TiltPlantOnSlope, settings, skeleton));
    CHECK(IsNear(skeleton.points[0].position, Vec3(0.0f, 0.0f, -100.0f), 0.01f));

    settings.pivot = PlantSlopePivot::Trunk;
    REQUIRE(Edit(&TiltPlantOnSlope, settings, around));
    CHECK(around.points[0].position == Vec3(100.0f, 0.0f, 0.0f));
}

TEST(PlantRotate_TurnsAroundTheParent) {
    PlantSkeleton before(TestAllocator());
    BuildGrownPlant(before);
    PlantSkeleton skeleton(TestAllocator());
    REQUIRE(skeleton.CopyFrom(before));
    PlantRotateBranchesSettings settings(TestAllocator());
    settings.rotation = 90.0f;
    settings.generationCount = 1;
    settings.startGeneration = 2;
    settings.alternate = false;
    settings.branchGradientBias = 1.0f;
    settings.branchGradient = TangentCurve(TestAllocator());
    REQUIRE(settings.branchGradient.TryAddKey(0.0f, 1.0f));
    REQUIRE(Edit(&RotatePlantBranches, settings, skeleton));
    // 점 4와 5는 높이 100에서 +X 쪽으로 뻗었다. 위를 축으로 90도 돌면 +Y 쪽이다.
    CHECK(IsNear(skeleton.points[5].position, Vec3(0.0f, 100.0f, 100.0f), 0.01f));
    CHECK(IsNear(skeleton.points[6].position, Vec3(-50.0f, 0.0f, 200.0f), 0.01f));
    // 번호 4(3세대)는 스스로 돌지 않고 부모를 따라간다.
    CHECK(IsNear(skeleton.points[7].position, Vec3(-50.0f, 50.0f, 100.0f), 0.01f));
    CHECK(IsNear(skeleton.growth[4].directions.apical, Vec3(0.0f, 1.0f, 0.0f)));
    CHECK(skeleton.points[3].position == before.points[3].position);
    CHECK(KeepsSegmentLengths(before, skeleton));
}

TEST(PlantRotate_TwigTurnsAroundItsUnturnedParent) {
    PlantSkeleton skeleton(TestAllocator());
    BuildGrownPlant(skeleton);
    PlantRotateBranchesSettings settings(TestAllocator());
    settings.rotation = 90.0f;
    settings.alternate = false;
    settings.branchGradientBias = 1.0f;
    settings.branchGradient = TangentCurve(TestAllocator());
    REQUIRE(settings.branchGradient.TryAddKey(0.0f, 1.0f));
    REQUIRE(Edit(&RotatePlantBranches, settings, skeleton));
    // 번호 4는 +X로 뻗은 부모에서 +Y로 났다. 먼저 X축으로 90도(+Y가 +Z), 이어 부모와 함께 위를
    // 축으로 돈다(+Z는 그대로).
    CHECK(IsNear(skeleton.points[4].position, Vec3(0.0f, 50.0f, 100.0f), 0.01f));
    CHECK(IsNear(skeleton.points[7].position, Vec3(0.0f, 50.0f, 150.0f), 0.01f));
}

TEST(PlantRotate_AlternatesFromForkToFork) {
    PlantSkeleton skeleton(TestAllocator());
    BuildGrownPlant(skeleton);
    PlantRotateBranchesSettings settings(TestAllocator());
    settings.rotation = 90.0f;
    settings.startGeneration = 2;
    settings.generationCount = 1;
    settings.branchGradientBias = 1.0f;
    settings.branchGradient = TangentCurve(TestAllocator());
    REQUIRE(settings.branchGradient.TryAddKey(0.0f, 1.0f));
    REQUIRE(Edit(&RotatePlantBranches, settings, skeleton));
    // 첫 갈래에서 뒤집혀 -90도, 둘째 갈래에서 다시 +90도다.
    CHECK(IsNear(skeleton.points[5].position, Vec3(0.0f, -100.0f, 100.0f), 0.01f));
    CHECK(IsNear(skeleton.points[6].position, Vec3(-50.0f, 0.0f, 200.0f), 0.01f));
}

TEST(PlantRotate_CurvesRunFromTheRootToTheTip) {
    // 줄기의 점 1은 식물과 가지의 1/3 자리다. 곧은 곡선이면 30도다.
    for (const float bias : {0.0f, 1.0f}) {
        PlantSkeleton skeleton(TestAllocator());
        BuildGrownPlant(skeleton);
        PlantRotateBranchesSettings settings(TestAllocator());
        settings.rotation = 90.0f;
        settings.alternate = false;
        settings.branchGradientBias = bias;
        REQUIRE(Edit(&RotatePlantBranches, settings, skeleton));
        const float angle = math::DegreesToRadians(30.0f);
        CHECK(IsNear(skeleton.points[4].position,
                     Vec3(50.0f * platform::PlatformMath::Cos(angle),
                          50.0f * platform::PlatformMath::Sin(angle), 100.0f),
                     0.01f));
    }
}

TEST(PlantRotate_RandomTurnsRepeatWithTheSeed) {
    PlantRotateBranchesSettings settings(TestAllocator());
    settings.randomness = 1.0f;
    settings.randomSeed = 7;
    PlantSkeleton first(TestAllocator());
    PlantSkeleton second(TestAllocator());
    PlantSkeleton other(TestAllocator());
    for (PlantSkeleton* skeleton : {&first, &second, &other}) {
        BuildGrownPlant(*skeleton);
        settings.randomSeed = skeleton == &other ? 8 : 7;
        REQUIRE(Edit(&RotatePlantBranches, settings, *skeleton));
    }

    CHECK(IsSameSkeleton(first, second));
    CHECK(!IsSameSkeleton(first, other));
}

TEST(PlantRotate_NeedsGrowth) {
    PlantSkeleton skeleton(TestAllocator());
    BuildSmallPlant(skeleton);
    PlantRotateBranchesSettings settings(TestAllocator());
    auto rotated = Edit(&RotatePlantBranches, settings, skeleton);
    REQUIRE(!rotated);
    CHECK(rotated.Error() == ErrorCode::NotReady);
}

} // namespace rocks::test::plant_bending_file
