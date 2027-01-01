// Scale, Recompute Radius, Carve, Remove Branches, Simplify 계산의 시험이다(Docs/Design/Foliage
// 15.4절, 15.6절).
#include "PlantEditTestSupport.h"

#include <Base/InitializerList.h>

namespace rocks::test::plant_trimming_file {

namespace {

using namespace rocks::plant;
using namespace plant_skeleton;

bool HasBranch(const PlantSkeleton& skeleton, uint32 number) noexcept {
    for (const PlantBranch& branch : skeleton.branches) {
        if (branch.number == number) {
            return true;
        }
    }

    return false;
}

// 작은 식물을 만들어 고친다.
template <class Settings>
void EditSmallPlant(Result<void> (*edit)(const Settings&, const PlantSkeletonTree&,
                                         PlantSkeleton&) noexcept,
                    const Settings& settings, PlantSkeleton& skeleton) noexcept {
    BuildSmallPlant(skeleton);
    REQUIRE(Edit(edit, settings, skeleton));
}

} // namespace

TEST(PlantScale_ScalesAroundEachBase) {
    PlantSkeleton skeleton(TestAllocator());
    BuildSmallPlant(skeleton);
    for (PlantPoint& point : skeleton.points) {
        point.position.x += 500.0f;
    }

    PlantScaleSettings settings;
    settings.scale = 2.0f;
    REQUIRE(Edit(&ScalePlant, settings, skeleton));
    CHECK(skeleton.points[0].position == Vec3(500.0f, 0.0f, 0.0f));
    CHECK(skeleton.points[5].position == Vec3(700.0f, 0.0f, 200.0f));
    CHECK(skeleton.points[1].radius == 6.0f);
    CHECK(skeleton.points[1].lengthFromRoot == 200.0f);
    CHECK(skeleton.points[7].lengthFromSeed == 400.0f);
}

TEST(PlantRadius_TrunkRadiusTapersByPointOrder) {
    PlantSkeleton skeleton(TestAllocator());
    PlantRadiusSettings settings(TestAllocator());
    settings.trunkRadius = 9.0f;
    EditSmallPlant(&RecomputePlantRadius, settings, skeleton);
    CHECK(IsNear(skeleton.points[0].radius, 9.0f));
    CHECK(IsNear(skeleton.points[1].radius, 6.0f));
    CHECK(IsNear(skeleton.points[3].radius, 0.0f));
    // 번호 2는 6에서 시작해 점 둘로 0까지 간다.
    CHECK(IsNear(skeleton.points[4].radius, 3.0f));
    CHECK(IsNear(skeleton.points[5].radius, 0.0f));
}

TEST(PlantRadius_ThickestPointOfEachPlantIsTheBase) {
    PlantSkeleton skeleton(TestAllocator());
    BuildSmallPlant(skeleton);
    skeleton.points[7].radius = 10.0f;
    const uint32 points[] = {AddPoint(skeleton, Vec3(900.0f, 0.0f, 0.0f), 2.0f),
                             AddPoint(skeleton, Vec3(900.0f, 0.0f, 50.0f), 1.0f)};
    AddBranch(skeleton, 20, 0, 2, 1, points);
    PlantRadiusSettings settings(TestAllocator());
    settings.mode = PlantRadiusMode::ScaleThickest;
    settings.radiusScale = 0.5f;
    REQUIRE(Edit(&RecomputePlantRadius, settings, skeleton));
    CHECK(IsNear(skeleton.points[0].radius, 5.0f));
    CHECK(IsNear(skeleton.points[8].radius, 1.0f));
}

TEST(PlantRadius_NegativeCurveGivesZero) {
    PlantSkeleton skeleton(TestAllocator());
    PlantRadiusSettings settings(TestAllocator());
    settings.taperProfile = TangentCurve(TestAllocator());
    REQUIRE(settings.taperProfile.TryAddKey(0.0f, -1.0f));
    EditSmallPlant(&RecomputePlantRadius, settings, skeleton);
    CHECK(skeleton.points[0].radius == 0.0f);
}

TEST(PlantRadius_SmoothTaperDropsBumps) {
    PlantSkeleton skeleton(TestAllocator());
    const float radii[] = {4.0f, 9.0f, 2.0f, 1.0f, 0.5f};
    uint32 points[5] = {};
    for (uint32 at = 0; at < 5; ++at) {
        const float height = 100.0f * static_cast<float>(at);
        points[at] = AddPoint(skeleton, Vec3(0.0f, 0.0f, height), radii[at], height);
    }

    AddBranch(skeleton, 1, 0, 1, 1, points);
    PlantRadiusSettings settings(TestAllocator());
    settings.mode = PlantRadiusMode::SmoothTaper;
    REQUIRE(Edit(&RecomputePlantRadius, settings, skeleton));
    // 9는 앞보다 굵어 버리고 4와 2의 가운데로 채운다.
    CHECK(skeleton.points[0].radius == 4.0f);
    CHECK(IsNear(skeleton.points[1].radius, 3.0f));
    CHECK(skeleton.points[2].radius == 2.0f);
    for (uint32 at = 1; at < 5; ++at) {
        CHECK(skeleton.points[at].radius <= skeleton.points[at - 1].radius);
    }
}

TEST(PlantRadius_SmoothTaperAcceptsZeroRadius) {
    PlantSkeleton skeleton(TestAllocator());
    BuildSmallPlant(skeleton);
    for (PlantPoint& point : skeleton.points) {
        point.radius = 0.0f;
    }

    PlantRadiusSettings settings(TestAllocator());
    settings.mode = PlantRadiusMode::SmoothTaper;
    CHECK(Edit(&RecomputePlantRadius, settings, skeleton));
    for (const PlantPoint& point : skeleton.points) {
        CHECK(point.radius == 0.0f);
    }
}

// 끝의 굵기(0.01 cm)보다 가는 식물을 굵게 하지 않는다.
TEST(PlantRadius_SmoothTaperKeepsThinPlantsThin) {
    PlantSkeleton skeleton(TestAllocator());
    const float radii[] = {0.008f, 0.006f, 0.02f, 0.03f};
    uint32 points[4] = {};
    for (uint32 at = 0; at < 4; ++at) {
        const float height = 100.0f * static_cast<float>(at);
        points[at] = AddPoint(skeleton, Vec3(0.0f, 0.0f, height), radii[at], height);
    }

    AddBranch(skeleton, 1, 0, 1, 1, points);
    PlantRadiusSettings settings(TestAllocator());
    settings.mode = PlantRadiusMode::SmoothTaper;
    REQUIRE(Edit(&RecomputePlantRadius, settings, skeleton));
    CHECK(skeleton.points[0].radius == 0.008f && skeleton.points[1].radius == 0.006f);
    CHECK(skeleton.points[2].radius <= 0.006f && skeleton.points[3].radius <= 0.006f);
}

TEST(PlantCarve_ZeroChangesNothing) {
    PlantSkeleton before(TestAllocator());
    BuildSmallPlant(before);
    // 가운데가 굵은 가지다. UE는 세기가 0이 아니어도 자르지 않은 이런 가지를 고친다.
    before.points[4].radius = 3.5f;
    for (const PlantCarveBasis basis :
         {PlantCarveBasis::LengthFromRoot, PlantCarveBasis::FromBottom, PlantCarveBasis::Height,
          PlantCarveBasis::Radius}) {
        PlantSkeleton skeleton(TestAllocator());
        REQUIRE(skeleton.CopyFrom(before));
        PlantCarveSettings settings;
        settings.basis = basis;
        REQUIRE(Edit(&CarvePlant, settings, skeleton));
        CHECK(IsSameSkeleton(before, skeleton));
    }
}

TEST(PlantCarve_CutsTheTipsByLength) {
    PlantSkeleton skeleton(TestAllocator());
    PlantCarveSettings settings;
    // 가장 긴 길이 300의 반인 150에서 자른다.
    settings.carve = 0.5f;
    EditSmallPlant(&CarvePlant, settings, skeleton);
    // 점 2를 150으로 옮겨 줄기의 끝으로 삼고, 거기 붙어 있던 번호 3은 없다.
    CHECK(!HasBranch(skeleton, 3));
    REQUIRE(skeleton.branches[0].pointCount == 3);
    CHECK(IsNear(skeleton.points[2].position, Vec3(0.0f, 0.0f, 150.0f), 0.01f));
    CHECK(IsNear(skeleton.points[2].lengthFromRoot, 150.0f, 0.01f));
    CHECK(IsNear(skeleton.points[2].lengthFromSeed, 150.0f, 0.01f));
    // 점 넷 가운데 2.5개가 남았으므로 밑동의 굵기 4도 그 비율만큼 남는다.
    CHECK(IsNear(skeleton.points[0].radius, 2.5f));
    // 길이 150인 점 4는 남고, 그 다음 점 5는 적어도 0.1만큼 떨어져 남는다.
    CHECK(HasBranch(skeleton, 2));
}

TEST(PlantCarve_MovedPointLosesItsBranches) {
    PlantSkeleton skeleton(TestAllocator());
    PlantCarveSettings settings;
    settings.basis = PlantCarveBasis::Height;
    settings.carve = 0.4f;
    EditSmallPlant(&CarvePlant, settings, skeleton);
    // 높이 180에서 자르므로 점 2가 옮겨진다. 번호 2와 4는 높이 100이라 그대로다.
    CHECK(!HasBranch(skeleton, 3));
    CHECK(HasBranch(skeleton, 2) && HasBranch(skeleton, 4));
    CHECK(IsNear(skeleton.points[2].position.z, 180.0f, 0.01f));
}

TEST(PlantCarve_RadiusCutsTheThinEnds) {
    PlantSkeleton skeleton(TestAllocator());
    PlantCarveSettings settings;
    settings.basis = PlantCarveBasis::Radius;
    settings.carve = 0.5f;
    EditSmallPlant(&CarvePlant, settings, skeleton);
    // 굵기 4부터 1 가운데 2.5보다 가는 쪽을 자른다. 점 2(굵기 2)가 옮겨진 끝이다.
    CHECK(skeleton.branches[0].pointCount == 3);
    CHECK(IsNear(skeleton.points[2].position.z, 150.0f, 0.01f));
}

TEST(PlantCarve_BottomDropsThePlantToItsGround) {
    PlantSkeleton skeleton(TestAllocator());
    BuildSmallPlant(skeleton);
    for (PlantPoint& point : skeleton.points) {
        point.position.z += 40.0f;
    }

    PlantCarveSettings settings;
    settings.basis = PlantCarveBasis::FromBottom;
    settings.carve = 0.5f;
    REQUIRE(Edit(&CarvePlant, settings, skeleton));
    // 길이 150에서 자른다. 점 1이 새 밑동이 되고 거기 붙은 번호 2와 그 아래는 없다.
    REQUIRE(skeleton.branches.Size() == 2);
    CHECK(HasBranch(skeleton, 3));
    CHECK(IsNear(skeleton.points[0].position, Vec3(0.0f, 0.0f, 40.0f), 0.01f));
    CHECK(skeleton.points[0].budNumber == 2);
    CHECK(skeleton.points[0].lengthFromRoot == 0.0f);
    CHECK(IsNear(skeleton.points[1].position.z, 90.0f, 0.01f));
    CHECK(IsNear(skeleton.points[1].lengthFromRoot, 50.0f, 0.01f));
}

TEST(PlantCarve_BottomLeavesStemsWithoutLength) {
    PlantSkeleton skeleton(TestAllocator());
    const uint32 single[] = {AddPoint(skeleton, Vec3(0.0f, 0.0f, 0.0f))};
    const uint32 flat[] = {AddPoint(skeleton, Vec3(50.0f, 0.0f, 0.0f)),
                           AddPoint(skeleton, Vec3(50.0f, 0.0f, 10.0f))};
    AddBranch(skeleton, 1, 0, 1, 1, single);
    AddBranch(skeleton, 2, 0, 2, 1, flat);
    for (const float carve : {0.5f, 1.0f}) {
        PlantCarveSettings settings;
        settings.basis = PlantCarveBasis::FromBottom;
        settings.carve = carve;
        REQUIRE(Edit(&CarvePlant, settings, skeleton));
        CHECK(skeleton.points.Size() == 3);
    }
}

TEST(PlantCarve_FullCarveLeavesAValidPlant) {
    for (const PlantCarveBasis basis :
         {PlantCarveBasis::LengthFromRoot, PlantCarveBasis::FromBottom, PlantCarveBasis::Height,
          PlantCarveBasis::Radius}) {
        PlantSkeleton skeleton(TestAllocator());
        PlantCarveSettings settings;
        settings.basis = basis;
        settings.carve = 1.0f;
        EditSmallPlant(&CarvePlant, settings, skeleton);
        CHECK(!skeleton.branches.IsEmpty());
        // 길이가 0인 마디가 생겨도 다음 노드가 돈다.
        PlantGravitySettings gravity;
        gravity.gravity = 5.0f;
        CHECK(Edit(&BendPlantByGravity, gravity, skeleton));
    }
}

TEST(PlantRemove_ShortBranchesGoWithTheirTwigs) {
    PlantSkeleton skeleton(TestAllocator());
    PlantRemoveBranchesSettings settings;
    // 번호 2는 길이 100, 번호 3은 50, 번호 4는 50이다.
    settings.threshold = 0.6f;
    EditSmallPlant(&RemovePlantBranches, settings, skeleton);
    CHECK(skeleton.branches.Size() == 2);
    CHECK(HasBranch(skeleton, 1) && HasBranch(skeleton, 2));

    PlantSkeleton all(TestAllocator());
    settings.threshold = 0.0f;
    EditSmallPlant(&RemovePlantBranches, settings, all);
    CHECK(all.branches.Size() == 4);
}

TEST(PlantRemove_LengthIsARatioInSmallPlants) {
    PlantSkeleton skeleton(TestAllocator());
    BuildSmallPlant(skeleton);
    for (PlantPoint& point : skeleton.points) {
        point.lengthFromRoot *= 0.001f;
    }

    PlantRemoveBranchesSettings settings;
    settings.threshold = 0.4f;
    REQUIRE(Edit(&RemovePlantBranches, settings, skeleton));
    CHECK(skeleton.branches.Size() == 4);
}

TEST(PlantRemove_ThinBranchesUseTheirOwnPoints) {
    PlantSkeleton skeleton(TestAllocator());
    PlantRemoveBranchesSettings settings;
    settings.basis = PlantRemoveBasis::Radius;
    // 번호 2의 밑동은 2 + 1/π, 번호 3과 4는 1이다.
    settings.threshold = 0.5f;
    EditSmallPlant(&RemovePlantBranches, settings, skeleton);
    CHECK(skeleton.branches.Size() == 2 && HasBranch(skeleton, 2));
}

TEST(PlantRemove_DarkBranchesAreRemoved) {
    PlantSkeleton skeleton(TestAllocator());
    BuildGrownPlant(skeleton);
    // 가지마다 끝에서 둘째 점의 빛을 본다: 번호 2는 점 4, 번호 3은 점 2, 번호 4는 점 4다.
    skeleton.growth[4].light.branch = 0.8f;
    skeleton.growth[2].light.branch = 0.0f;
    PlantRemoveBranchesSettings settings;
    settings.basis = PlantRemoveBasis::Light;
    settings.threshold = 0.1f;
    REQUIRE(Edit(&RemovePlantBranches, settings, skeleton));
    CHECK(skeleton.branches.Size() == 3);
    CHECK(!HasBranch(skeleton, 3));
}

TEST(PlantRemove_YoungAndDeepBranches) {
    PlantSkeleton skeleton(TestAllocator());
    BuildGrownPlant(skeleton);
    // 가지의 나이로 견준다. 눈의 나이는 모두 같게 두어 그것을 읽으면 아무것도 빠지지 않는다.
    for (PlantBudGrowth& bud : skeleton.growth) {
        bud.development.budAge = 10;
    }

    skeleton.growth[0].development.branchAge = 10;
    skeleton.growth[5].development.branchAge = 8;
    skeleton.growth[6].development.branchAge = 2;
    skeleton.growth[7].development.branchAge = 5;
    PlantSkeleton deep(TestAllocator());
    REQUIRE(deep.CopyFrom(skeleton));
    PlantRemoveBranchesSettings settings;
    settings.basis = PlantRemoveBasis::Age;
    settings.threshold = 0.3f;
    REQUIRE(Edit(&RemovePlantBranches, settings, skeleton));
    CHECK(skeleton.branches.Size() == 3 && !HasBranch(skeleton, 3));

    settings.basis = PlantRemoveBasis::Generation;
    settings.threshold = 0.4f;
    REQUIRE(Edit(&RemovePlantBranches, settings, deep));
    CHECK(deep.branches.Size() == 3 && !HasBranch(deep, 4));
}

// 붙은 점뿐인 가지는 부모의 점으로 재지 않는다. 세대는 있다.
TEST(PlantRemove_BranchWithoutItsOwnPoint) {
    for (const PlantRemoveBasis basis :
         {PlantRemoveBasis::Length, PlantRemoveBasis::Radius, PlantRemoveBasis::Light,
          PlantRemoveBasis::Age, PlantRemoveBasis::Generation}) {
        PlantSkeleton skeleton(TestAllocator());
        BuildGrownPlant(skeleton);
        for (PlantBudGrowth& bud : skeleton.growth) {
            bud.development.branchAge = 1;
            bud.light.branch = 1.0f;
        }

        const uint32 bud[] = {3};
        AddBranch(skeleton, 5, 1, 1, 2, bud);
        PlantRemoveBranchesSettings settings;
        settings.basis = basis;
        settings.threshold = 0.1f;
        REQUIRE(Edit(&RemovePlantBranches, settings, skeleton));
        CHECK(HasBranch(skeleton, 5) == (basis == PlantRemoveBasis::Generation));
        CHECK(HasBranch(skeleton, 2) && HasBranch(skeleton, 3) && HasBranch(skeleton, 4));
    }
}

TEST(PlantRemove_TrunkAlwaysStays) {
    PlantSkeleton skeleton(TestAllocator());
    BuildGrownPlant(skeleton);
    PlantRemoveBranchesSettings settings;
    settings.basis = PlantRemoveBasis::Light;
    settings.threshold = 1.0f;
    REQUIRE(Edit(&RemovePlantBranches, settings, skeleton));
    REQUIRE(skeleton.branches.Size() == 1);
    CHECK(skeleton.branches[0].IsTrunk());
}

TEST(PlantSimplify_KeepsForksAndEnds) {
    PlantSkeleton skeleton(TestAllocator());
    PlantSimplifySettings settings;
    settings.amount = 1.0f;
    EditSmallPlant(&SimplifyPlant, settings, skeleton);
    // 작은 식물의 점은 모두 갈라지는 점이거나 끝이다.
    CHECK(skeleton.points.Size() == 8);
}

TEST(PlantSimplify_RemovesTheFlattestPointsFirst) {
    const float sides[] = {0.0f, 1.0f, 0.0f, 10.0f, 0.0f};
    // 0.7이면 허용 오차가 7이다. 10만큼 벗어난 점만 남고, 그 점까지의 직선에서 6.7쯤 벗어난 점은
    // 없어진다.
    for (const float amount : {0.7f, 1.0f}) {
        PlantSkeleton skeleton(TestAllocator());
        uint32 points[5] = {};
        for (uint32 at = 0; at < 5; ++at) {
            points[at] = AddPoint(skeleton, Vec3(sides[at], 0.0f, 100.0f * static_cast<float>(at)));
        }

        AddBranch(skeleton, 1, 0, 1, 1, points);
        PlantSimplifySettings settings;
        settings.amount = amount;
        REQUIRE(Edit(&SimplifyPlant, settings, skeleton));
        if (amount == 1.0f) {
            CHECK(skeleton.points.Size() == 2);
        } else {
            REQUIRE(skeleton.points.Size() == 3);
            CHECK(skeleton.points[1].position.x == 10.0f);
        }
    }
}

TEST(PlantEdits_EmptySkeletonIsFine) {
    PlantSkeleton skeleton(TestAllocator());
    PlantGravitySettings gravity;
    gravity.gravity = 1.0f;
    PlantSlopeSettings slope;
    slope.slopeAngle = 10.0f;
    PlantRotateBranchesSettings rotate(TestAllocator());
    rotate.rotation = 10.0f;
    PlantScaleSettings scale;
    scale.scale = 2.0f;
    PlantRadiusSettings radius(TestAllocator());
    PlantCarveSettings carve;
    carve.carve = 0.5f;
    PlantRemoveBranchesSettings remove;
    remove.threshold = 0.5f;
    PlantSimplifySettings simplify;
    simplify.amount = 0.5f;
    CHECK(Edit(&BendPlantByGravity, gravity, skeleton));
    CHECK(Edit(&TiltPlantOnSlope, slope, skeleton));
    CHECK(Edit(&RotatePlantBranches, rotate, skeleton));
    CHECK(Edit(&ScalePlant, scale, skeleton));
    CHECK(Edit(&RecomputePlantRadius, radius, skeleton));
    CHECK(Edit(&CarvePlant, carve, skeleton));
    CHECK(Edit(&RemovePlantBranches, remove, skeleton));
    CHECK(Edit(&SimplifyPlant, simplify, skeleton));
}

} // namespace rocks::test::plant_trimming_file
