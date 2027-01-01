// 식물 뼈대의 규칙, 순회, 빼기의 시험이다(Docs/Design/Foliage 15.2절, 15.6절).
#include "PlantSkeletonTestSupport.h"

#include <Core/Move.h>
#include <Platform/PlatformMath.h>
#include <PlantGraphTools/Skeleton/PlantSkeletonRemoval.h>

namespace rocks::test::plant_skeleton_file {

namespace {

using namespace rocks::plant;
using plant_skeleton::AddBranch;
using plant_skeleton::AddPoint;
using plant_skeleton::BuildSmallPlant;
using plant_skeleton::TestAllocator;

PlantSkeletonFault FaultOf(const PlantSkeleton& skeleton) noexcept {
    PlantSkeletonTree tree(TestAllocator());
    PlantSkeletonFault fault = PlantSkeletonFault::None;
    const bool isBuilt = static_cast<bool>(tree.Build(skeleton, fault));
    CHECK(isBuilt == (fault == PlantSkeletonFault::None));
    CHECK(isBuilt || tree.Order().IsEmpty());
    return fault;
}

// 작은 식물을 edit로 망가뜨린 뒤의 잘못이다.
template <class Edit>
PlantSkeletonFault FaultAfter(Edit&& edit) noexcept {
    PlantSkeleton skeleton(TestAllocator());
    BuildSmallPlant(skeleton);
    edit(skeleton);
    return FaultOf(skeleton);
}

bool IsSame(Span<const uint32> actual, Span<const uint32> expected) noexcept {
    if (actual.Size() != expected.Size()) {
        return false;
    }

    for (usize index = 0; index < actual.Size(); ++index) {
        if (actual[index] != expected[index]) {
            return false;
        }
    }

    return true;
}

// 표시할 점과 가지를 빼고 남은 뼈대가 규칙을 지키는지 본다.
void Remove(PlantSkeleton& skeleton, Span<const uint32> points,
            Span<const uint32> branches) noexcept {
    PlantSkeletonTree tree(TestAllocator());
    PlantSkeletonFault fault = PlantSkeletonFault::None;
    REQUIRE(tree.Build(skeleton, fault));
    Array<bool> isPointRemoved(TestAllocator());
    Array<bool> isBranchRemoved(TestAllocator());
    REQUIRE(isPointRemoved.TryResize(skeleton.points.Size()));
    REQUIRE(isBranchRemoved.TryResize(skeleton.branches.Size()));
    for (const uint32 point : points) {
        isPointRemoved[point] = true;
    }

    for (const uint32 branch : branches) {
        isBranchRemoved[branch] = true;
    }

    REQUIRE(RemoveFromPlantSkeleton(skeleton, tree, isPointRemoved.View(), isBranchRemoved.View()));
    CHECK(FaultOf(skeleton) == PlantSkeletonFault::None);
}

} // namespace

TEST(PlantSkeleton_EmptyAndSmallPlantsAreValid) {
    PlantSkeleton skeleton(TestAllocator());
    CHECK(FaultOf(skeleton) == PlantSkeletonFault::None);

    BuildSmallPlant(skeleton);
    CHECK(FaultOf(skeleton) == PlantSkeletonFault::None);
    CHECK(!skeleton.HasGrowth());
    REQUIRE(skeleton.growth.TryResize(skeleton.points.Size()));
    CHECK(skeleton.HasGrowth());
    CHECK(FaultOf(skeleton) == PlantSkeletonFault::None);
}

TEST(PlantSkeleton_SinglePointTrunkIsValid) {
    PlantSkeleton skeleton(TestAllocator());
    const uint32 points[] = {AddPoint(skeleton, Vec3(0.0f, 0.0f, 0.0f))};
    AddBranch(skeleton, 1, 0, 1, 1, points);
    CHECK(FaultOf(skeleton) == PlantSkeletonFault::None);
}

TEST(PlantSkeleton_ValuesMustBeFinite) {
    const float nan = platform::PlatformMath::QuietNaN<float>();
    CHECK(FaultAfter([&](PlantSkeleton& s) { s.points[2].position.y = nan; }) ==
          PlantSkeletonFault::BadValue);
    CHECK(FaultAfter([&](PlantSkeleton& s) { s.points[2].radius = -1.0f; }) ==
          PlantSkeletonFault::BadValue);
    CHECK(FaultAfter([&](PlantSkeleton& s) { s.points[2].lengthFromSeed = nan; }) ==
          PlantSkeletonFault::BadValue);
    CHECK(FaultAfter([&](PlantSkeleton& s) {
              (void)s.growth.TryResize(s.points.Size());
              s.growth[3].light.resource = nan;
          }) == PlantSkeletonFault::BadValue);
    CHECK(FaultAfter([&](PlantSkeleton& s) { (void)s.growth.TryResize(3); }) ==
          PlantSkeletonFault::GrowthSize);
}

TEST(PlantSkeleton_NumbersMustBeUnique) {
    CHECK(FaultAfter([](PlantSkeleton& s) { s.points[3].budNumber = 0; }) ==
          PlantSkeletonFault::BadNumber);
    CHECK(FaultAfter([](PlantSkeleton& s) { s.points[3].budNumber = s.points[1].budNumber; }) ==
          PlantSkeletonFault::BadNumber);
    CHECK(FaultAfter([](PlantSkeleton& s) { s.branches[2].number = 2; }) ==
          PlantSkeletonFault::BadNumber);
    CHECK(FaultAfter([](PlantSkeleton& s) { s.branches[2].number = 0; }) ==
          PlantSkeletonFault::BadNumber);
    // 다음 번호는 쓴 번호보다 크다.
    CHECK(FaultAfter([](PlantSkeleton& s) { s.nextBudNumber = 8; }) ==
          PlantSkeletonFault::BadNumber);
    CHECK(FaultAfter([](PlantSkeleton& s) { s.nextBranchNumber = 4; }) ==
          PlantSkeletonFault::BadNumber);
}

TEST(PlantSkeleton_BranchRangesMustCoverTheList) {
    CHECK(FaultAfter([](PlantSkeleton& s) { s.branches[1].pointCount = 0; }) ==
          PlantSkeletonFault::BadRange);
    CHECK(FaultAfter([](PlantSkeleton& s) { s.branches[1].firstPoint = 0; }) ==
          PlantSkeletonFault::BadRange);
    CHECK(FaultAfter([](PlantSkeleton& s) { s.branches[3].pointCount = 0xffffffffu; }) ==
          PlantSkeletonFault::BadRange);
    CHECK(FaultAfter([](PlantSkeleton& s) { (void)s.branchPoints.TryPushBack(0); }) ==
          PlantSkeletonFault::BadRange);
    CHECK(FaultAfter([](PlantSkeleton& s) { s.branchPoints[2] = 8; }) ==
          PlantSkeletonFault::BadRange);
}

TEST(PlantSkeleton_ParentsMustExistInTheSamePlant) {
    CHECK(FaultAfter([](PlantSkeleton& s) { s.branches[3].parentNumber = 9; }) ==
          PlantSkeletonFault::BadParent);
    // 자기 자신이 부모이거나 서로가 부모이면 세대가 맞을 수 없다.
    CHECK(FaultAfter([](PlantSkeleton& s) { s.branches[3].parentNumber = 4; }) ==
          PlantSkeletonFault::BadPlant);
    CHECK(FaultAfter([](PlantSkeleton& s) {
              s.branches[1].parentNumber = 4;
              s.branches[1].generation = 4;
          }) == PlantSkeletonFault::BadPlant);
    CHECK(FaultAfter([](PlantSkeleton& s) { s.branches[3].plantNumber = 2; }) ==
          PlantSkeletonFault::BadPlant);
    // 한 식물에 줄기가 둘이다.
    CHECK(FaultAfter([](PlantSkeleton& s) { s.branches[2].parentNumber = 0; }) ==
          PlantSkeletonFault::BadPlant);
}

TEST(PlantSkeleton_OnlyTheFirstPointIsShared) {
    CHECK(FaultAfter([](PlantSkeleton& s) { s.branchPoints[4] = 5; }) ==
          PlantSkeletonFault::BadSharing);
    CHECK(FaultAfter([](PlantSkeleton& s) { s.branchPoints[6] = 3; }) ==
          PlantSkeletonFault::BadSharing);
    CHECK(FaultAfter([](PlantSkeleton& s) { AddPoint(s, Vec3(1.0f, 2.0f, 3.0f)); }) ==
          PlantSkeletonFault::LoosePoint);
}

TEST(PlantSkeleton_BranchMayStartAtTheFirstPointOfItsParent) {
    PlantSkeleton skeleton(TestAllocator());
    BuildSmallPlant(skeleton);
    // 번호 4를 번호 2의 첫 점(줄기의 점 1)에 붙인다.
    skeleton.branchPoints[9] = 1;
    PlantSkeletonTree tree(TestAllocator());
    PlantSkeletonFault fault = PlantSkeletonFault::None;
    REQUIRE(tree.Build(skeleton, fault));
    CHECK(tree.Parent(3) == 1);
    CHECK(tree.AttachIndex(3) == 0);
}

TEST(PlantSkeleton_TreeFollowsAttachPoints) {
    PlantSkeleton skeleton(TestAllocator());
    BuildSmallPlant(skeleton);
    PlantSkeletonTree tree(TestAllocator());
    PlantSkeletonFault fault = PlantSkeletonFault::None;
    REQUIRE(tree.Build(skeleton, fault));
    CHECK(tree.Parent(0) == PlantSkeletonTree::NoBranch);
    CHECK(tree.Parent(1) == 0);
    CHECK(tree.Parent(3) == 1);
    CHECK(tree.AttachIndex(1) == 1);
    CHECK(tree.AttachIndex(2) == 2);
    CHECK(tree.AttachIndex(3) == 1);
    const uint32 ofTrunk[] = {1, 2};
    CHECK(IsSame(tree.Children(0), ofTrunk));
    CHECK(tree.Children(3).IsEmpty());
    // 끝 쪽에 붙은 자식부터 그 아래까지 돈다.
    const uint32 order[] = {0, 2, 1, 3};
    CHECK(IsSame(tree.Order(), order));
}

TEST(PlantSkeleton_ChildrenOnOnePointKeepTheirOrder) {
    PlantSkeleton skeleton(TestAllocator());
    BuildSmallPlant(skeleton);
    const uint32 extra[] = {2, AddPoint(skeleton, Vec3(0.0f, -50.0f, 200.0f))};
    AddBranch(skeleton, 7, 1, 1, 2, extra);
    PlantSkeletonTree tree(TestAllocator());
    PlantSkeletonFault fault = PlantSkeletonFault::None;
    REQUIRE(tree.Build(skeleton, fault));
    const uint32 children[] = {1, 2, 4};
    const uint32 order[] = {0, 2, 4, 1, 3};
    CHECK(IsSame(tree.Children(0), children));
    CHECK(IsSame(tree.Order(), order));
}

TEST(PlantSkeleton_DeepChainsNeedNoStack) {
    constexpr uint32 Count = 50000;
    PlantSkeleton skeleton(TestAllocator());
    uint32 last = AddPoint(skeleton, Vec3(0.0f, 0.0f, 0.0f));
    for (uint32 index = 0; index < Count; ++index) {
        const uint32 next = AddPoint(skeleton, Vec3(0.0f, 0.0f, static_cast<float>(index + 1)));
        const uint32 points[] = {last, next};
        AddBranch(skeleton, index + 1, index, 1, index + 1, points);
        last = next;
    }

    PlantSkeletonTree tree(TestAllocator());
    PlantSkeletonFault fault = PlantSkeletonFault::None;
    REQUIRE(tree.Build(skeleton, fault));
    REQUIRE(tree.Order().Size() == Count);
    CHECK(tree.Order()[Count - 1] == Count - 1);

    const uint32 middle[] = {Count / 2};
    Remove(skeleton, {}, middle);
    CHECK(skeleton.branches.Size() == Count / 2);
    CHECK(skeleton.points.Size() == Count / 2 + 1);
}

TEST(PlantSkeleton_RemovingABranchTakesWhatGrowsFromIt) {
    PlantSkeleton skeleton(TestAllocator());
    BuildSmallPlant(skeleton);
    REQUIRE(skeleton.growth.TryResize(skeleton.points.Size()));
    skeleton.growth[6].development.budAge = 6;
    const uint32 low[] = {1};
    Remove(skeleton, {}, low);
    REQUIRE(skeleton.branches.Size() == 2);
    CHECK(skeleton.branches[1].number == 3);
    REQUIRE(skeleton.points.Size() == 5);
    CHECK(skeleton.points[4].budNumber == 7);
    CHECK(skeleton.growth[4].development.budAge == 6);
    const uint32 high[] = {2, 4};
    CHECK(IsSame(skeleton.PointsOf(skeleton.branches[1]), high));
}

TEST(PlantSkeleton_RemovingAnAttachPointTakesTheBranch) {
    PlantSkeleton skeleton(TestAllocator());
    BuildSmallPlant(skeleton);
    const uint32 second[] = {1};
    Remove(skeleton, second, {});
    REQUIRE(skeleton.branches.Size() == 2);
    const uint32 trunk[] = {0, 1, 2};
    CHECK(IsSame(skeleton.PointsOf(skeleton.branches[0]), trunk));
    CHECK(skeleton.branches[1].number == 3);
}

TEST(PlantSkeleton_BranchWithOnlyItsAttachPointIsRemoved) {
    PlantSkeleton skeleton(TestAllocator());
    BuildSmallPlant(skeleton);
    const uint32 tip[] = {6};
    Remove(skeleton, tip, {});
    REQUIRE(skeleton.branches.Size() == 3);
    CHECK(skeleton.branches[2].number == 4);
    // 마지막 번호가 빠져도 다음 번호는 그대로다. 그 번호를 다시 쓰지 않는다.
    const uint32 last[] = {6};
    Remove(skeleton, last, {});
    REQUIRE(skeleton.branches.Size() == 2);
    CHECK(skeleton.nextBudNumber == 9 && skeleton.nextBranchNumber == 5);
}

TEST(PlantSkeleton_RemovingOnePlantKeepsTheOther) {
    PlantSkeleton skeleton(TestAllocator());
    BuildSmallPlant(skeleton);
    const uint32 low = AddPoint(skeleton, Vec3(500.0f, 0.0f, 0.0f));
    const uint32 points[] = {low, AddPoint(skeleton, Vec3(500.0f, 0.0f, 90.0f))};
    AddBranch(skeleton, 9, 0, 2, 1, points);
    const uint32 trunk[] = {0};
    Remove(skeleton, {}, trunk);
    REQUIRE(skeleton.branches.Size() == 1);
    CHECK(skeleton.branches[0].number == 9);
    REQUIRE(skeleton.points.Size() == 2);
    CHECK(skeleton.points[1].position.z == 90.0f);
}

TEST(PlantSkeleton_RemovalChecksItsInput) {
    PlantSkeleton skeleton(TestAllocator());
    BuildSmallPlant(skeleton);
    PlantSkeletonTree tree(TestAllocator());
    const bool few[] = {true};
    auto removed = RemoveFromPlantSkeleton(skeleton, tree, few, few);
    REQUIRE(!removed);
    CHECK(removed.Error() == ErrorCode::InvalidArgument);
    CHECK(skeleton.points.Size() == 8);
}

TEST(PlantSkeleton_CopyIsSeparate) {
    PlantSkeleton skeleton(TestAllocator());
    BuildSmallPlant(skeleton);
    PlantSkeleton copy(TestAllocator());
    AddPoint(copy, Vec3(1.0f, 1.0f, 1.0f));
    REQUIRE(copy.CopyFrom(skeleton));
    REQUIRE(copy.CopyFrom(copy));
    copy.points[0].radius = 30.0f;
    CHECK(copy.points.Size() == 8);
    CHECK(copy.branches.Size() == 4);
    CHECK(copy.nextBudNumber == 9 && copy.nextBranchNumber == 5);
    CHECK(skeleton.points[0].radius == 4.0f);
    CHECK(copy.ByteSize() >= 8 * sizeof(PlantPoint) + 4 * sizeof(PlantBranch));
}

} // namespace rocks::test::plant_skeleton_file
