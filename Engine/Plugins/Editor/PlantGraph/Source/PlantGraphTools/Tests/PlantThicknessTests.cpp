// 메시를 만들기 전의 굵기 시험이다(Docs/Design/Foliage 17.4절, 17.10절).
#include "../Private/Body/PlantThickness.h"
#include "PlantBodyTestSupport.h"

#include <Base/InitializerList.h>

namespace rocks::test::plant_thickness_file {

namespace {

using namespace plant_body;

// 작은 식물의 굵기다: 줄기 4, 3, 2, 1, 번호 2의 점 4와 5가 2와 1, 나머지가 1이다.
Result<void> Shape(const PlantBranchRadiusSettings& settings, PlantSkeleton& skeleton) noexcept {
    PlantSkeletonTree tree(TestAllocator());
    PlantSkeletonFault fault = PlantSkeletonFault::None;
    if (auto built = tree.Build(skeleton, fault); !built) {
        return built;
    }

    return ShapePlantThickness(settings, tree, skeleton);
}

bool AddScale(PlantBranchRadiusSettings& settings, float scale) noexcept {
    return static_cast<bool>(settings.generationScales.TryPushBack(scale));
}

} // namespace

TEST(PlantThickness_DefaultsKeepTheRadius) {
    PlantSkeleton skeleton(TestAllocator());
    BuildSmallPlant(skeleton);
    PlantSkeleton before(TestAllocator());
    REQUIRE(before.CopyFrom(skeleton));
    REQUIRE(Shape(PlantBranchRadiusSettings(TestAllocator()), skeleton));
    CHECK(skeleton.points == before.points);
}

TEST(PlantThickness_DaVinciUsesEachPlantsRoot) {
    PlantSkeleton skeleton(TestAllocator());
    BuildPole(skeleton, 3, 6.0f);
    const uint32 second[] = {AddPoint(skeleton, Vec3(900.0f, 0.0f, 0.0f), 2.0f, 0.0f),
                             AddPoint(skeleton, Vec3(900.0f, 0.0f, 50.0f), 2.0f, 50.0f)};
    AddBranch(skeleton, 2, 0, 2, 1, second);
    // 셋째 식물은 쌓인 값이 없다.
    const uint32 third[] = {AddPoint(skeleton, Vec3(1800.0f, 0.0f, 0.0f), 5.0f, 0.0f)};
    AddBranch(skeleton, 3, 0, 3, 1, third);
    AddGrowth(skeleton);
    const float wood[] = {8.0f, 4.0f, 2.0f, 10.0f, 5.0f, 0.0f};
    for (usize at = 0; at < 6; ++at) {
        skeleton.growth[at].meristem.daVinci = wood[at];
    }

    PlantBranchRadiusSettings settings(TestAllocator());
    settings.daVinciStrength = 1.0f;
    REQUIRE(Shape(settings, skeleton));
    const float expected[] = {6.0f, 3.0f, 1.5f, 2.0f, 1.0f, 5.0f};
    for (usize at = 0; at < 6; ++at) {
        CHECK(math::IsNearlyEqual(skeleton.points[at].radius, expected[at], 1.0e-5f));
    }

    settings.daVinciStrength = 0.5f;
    skeleton.points[1].radius = 6.0f;
    REQUIRE(Shape(settings, skeleton));
    CHECK(math::IsNearlyEqual(skeleton.points[1].radius, 4.5f, 1.0e-5f));
}

TEST(PlantThickness_DaVinciNeedsGrowth) {
    PlantSkeleton skeleton(TestAllocator());
    BuildSmallPlant(skeleton);
    PlantBranchRadiusSettings settings(TestAllocator());
    settings.daVinciStrength = 0.5f;
    const auto shaped = Shape(settings, skeleton);
    REQUIRE(!shaped);
    CHECK(shaped.Error() == ErrorCode::NotReady);
}

TEST(PlantThickness_RampWorksWithinItsGeneration) {
    PlantSkeleton skeleton(TestAllocator());
    BuildSmallPlant(skeleton);
    PlantBranchRadiusSettings settings(TestAllocator());
    PlantRadiusRampSettings ramp(TestAllocator());
    REQUIRE(ramp.HasDefaultCurves());
    ramp.curve = TangentCurve(TestAllocator());
    REQUIRE(ramp.curve.TryAddKey(0.0f, 0.5f));
    REQUIRE(ramp.curve.TryAddKey(1.0f, 1.0f));
    REQUIRE(settings.generationRamps.TryPushBack(Move(ramp)));
    REQUIRE(Shape(settings, skeleton));
    // 줄기는 1–4: 끝의 0이 0.5가 되어 2.5다. 항목이 하나여도 2세대는 자기 범위(1–2)로 잰다.
    CHECK(math::IsNearlyEqual(skeleton.points[0].radius, 4.0f, 1.0e-5f));
    CHECK(math::IsNearlyEqual(skeleton.points[3].radius, 2.5f, 1.0e-5f));
    CHECK(math::IsNearlyEqual(skeleton.points[4].radius, 2.0f, 1.0e-5f));
    CHECK(math::IsNearlyEqual(skeleton.points[5].radius, 1.5f, 1.0e-5f));
    // 3세대는 점이 하나라 범위가 없다.
    CHECK(skeleton.points[7].radius == 1.0f);
}

TEST(PlantThickness_MinimumOnlyRaises) {
    PlantSkeleton skeleton(TestAllocator());
    BuildSmallPlant(skeleton);
    PlantBranchRadiusSettings settings(TestAllocator());
    settings.minRadius = 0.5f;
    REQUIRE(Shape(settings, skeleton));
    // 1–4가 2–4가 된다.
    CHECK(math::IsNearlyEqual(skeleton.points[0].radius, 4.0f, 1.0e-5f));
    CHECK(math::IsNearlyEqual(skeleton.points[3].radius, 2.0f, 1.0e-5f));
    CHECK(math::IsNearlyEqual(skeleton.points[4].radius, 2.0f + 2.0f / 3.0f, 1.0e-5f));

    PlantSkeleton kept(TestAllocator());
    REQUIRE(kept.CopyFrom(skeleton));
    settings.minRadius = 0.25f;
    REQUIRE(Shape(settings, kept));
    CHECK(kept.points == skeleton.points);
}

TEST(PlantThickness_LastScaleServesLaterGenerations) {
    PlantSkeleton skeleton(TestAllocator());
    BuildSmallPlant(skeleton);
    PlantBranchRadiusSettings settings(TestAllocator());
    REQUIRE(AddScale(settings, 2.0f));
    REQUIRE(AddScale(settings, 0.5f));
    REQUIRE(Shape(settings, skeleton));
    // 붙은 점 1과 2는 줄기의 배율만 받는다.
    CHECK(skeleton.points[1].radius == 6.0f);
    CHECK(skeleton.points[2].radius == 4.0f);
    CHECK(skeleton.points[4].radius == 1.0f);
    CHECK(skeleton.points[7].radius == 0.5f);
}

TEST(PlantThickness_ZeroAndEmptyPlantsStay) {
    PlantBranchRadiusSettings settings(TestAllocator());
    settings.minRadius = 0.5f;
    PlantSkeleton empty(TestAllocator());
    CHECK(Shape(settings, empty));
    PlantSkeleton skeleton(TestAllocator());
    BuildPole(skeleton, 3, 0.0f);
    REQUIRE(Shape(settings, skeleton));
    CHECK(skeleton.points[1].radius == 0.0f);
}

TEST(PlantThickness_BaseRadiusHasFourCases) {
    PlantSkeleton skeleton(TestAllocator());
    BuildSmallPlant(skeleton);
    PlantSkeletonTree tree(TestAllocator());
    PlantSkeletonFault fault = PlantSkeletonFault::None;
    REQUIRE(tree.Build(skeleton, fault));
    Array<float> radii(TestAllocator());
    REQUIRE(MeasureBaseRadii(tree, skeleton, radii));
    REQUIRE(radii.Size() == 4);
    CHECK(radii[0] == 4.0f);
    // 점 셋: 2 + (2 − 1) ÷ π.
    CHECK(math::IsNearlyEqual(radii[1], 2.0f + 1.0f / math::Pi<float>, 1.0e-5f));
    // 점 둘이면 둘째 점의 굵기다.
    CHECK(radii[2] == 1.0f);
    // 굵기가 0이면 부모가 가늘어지는 만큼이다.
    skeleton.points[6].radius = 0.0f;
    REQUIRE(MeasureBaseRadii(tree, skeleton, radii));
    CHECK(radii[2] == 1.0f);

    // 부모의 첫 점에 붙었으면 그 굵기의 0.8이다.
    PlantSkeleton low(TestAllocator());
    BuildPole(low, 2, 5.0f);
    const uint32 points[] = {0, AddPoint(low, Vec3(50.0f, 0.0f, 0.0f), 0.0f, 50.0f)};
    AddBranch(low, 2, 1, 1, 2, points);
    REQUIRE(tree.Build(low, fault));
    REQUIRE(MeasureBaseRadii(tree, low, radii));
    CHECK(radii[1] == 4.0f);
}

// 세대의 번호가 커도 번호만큼 메모리를 쓰지 않는다.
TEST(PlantThickness_GenerationsMayBeFarApart) {
    PlantSkeleton skeleton(TestAllocator());
    BuildSmallPlant(skeleton);
    skeleton.branches[3].generation = 4000000000u;
    skeleton.points[7].radius = 0.5f;
    PlantBranchRadiusSettings settings(TestAllocator());
    REQUIRE(settings.generationRamps.TryPushBack(PlantRadiusRampSettings(TestAllocator())));
    REQUIRE(Shape(settings, skeleton));
    CHECK(skeleton.points[7].radius == 0.5f);
}

} // namespace rocks::test::plant_thickness_file
