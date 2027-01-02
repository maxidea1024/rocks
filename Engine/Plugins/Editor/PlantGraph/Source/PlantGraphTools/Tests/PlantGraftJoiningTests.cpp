// 접붙이기의 붙는 점, 변환, 굵기와 성장 자료의 시험이다(Docs/Design/Foliage 17.20절).
#include "PlantGraftTestSupport.h"

#include <Base/InitializerList.h>

namespace rocks::test::plant_graft_joining {

namespace {

using namespace plant_graft;

// 나무의 가지 차례다(BuildSmallPlant).
constexpr uint32 Trunk = 0;
constexpr uint32 Low = 1;
constexpr uint32 High = 2;
// 나무의 가지가 넷이라 붙은 것은 그 뒤다.
constexpr usize FirstNew = 4;

// Y축으로 90도다.
const Quat TurnToX(0.0f, 0.70710678f, 0.0f, 0.70710678f);

} // namespace

// 마디 가운데에는 점을 넣고, 앞뒤 점에 가까우면 그 점에 붙인다.
TEST(PlantGraftJoining_FindsTheAttachPoint) {
    GraftBed bed;
    const PlantGraft grafts[] = {
        GraftAt(Trunk, 1, 0.5f),   GraftAt(Trunk, 1, 0.505f), GraftAt(Trunk, 1, 0.75f),
        GraftAt(Trunk, 1, 0.005f), GraftAt(Trunk, 1, 0.995f), GraftAt(Trunk, 0, 0.0f),
        GraftAt(Trunk, 2, 0.995f),
    };
    REQUIRE(bed.Joins(grafts));
    CHECK(bed.placed[0].point == 8 && bed.placed[1].point == 8 && bed.placed[2].point == 9);
    CHECK(bed.placed[3].point == 1 && bed.placed[4].point == 2 && bed.placed[5].point == 0);
    CHECK(bed.placed[6].point == 3 && bed.placed[6].isAtEnd);
    for (usize at = 0; at < 6; ++at) {
        CHECK(!bed.placed[at].isAtEnd);
    }

    // 줄기: 0, 1, 새 점 둘, 2, 3과 이은 나무의 점 둘이다.
    REQUIRE(bed.result.branches[Trunk].pointCount == 8);
    CHECK(IsNearTo(bed.PointOf(Trunk, 2).position, Vec3(0.0f, 0.0f, 150.0f)));
    CHECK(IsNearTo(bed.PointOf(Trunk, 3).position, Vec3(0.0f, 0.0f, 175.0f)));
    CHECK(IsNearTo(bed.PointOf(Trunk, 2).lengthFromRoot, 150.0f));
    CHECK(bed.BudOf(Trunk, 2).meristem.degradation == 0.125f);
    CHECK(HasDistinctKeys(bed.result));
    CHECK(bed.result.nextBudNumber == 8 + 2 + 7 * 4 + 1);
}

// 순서가 뒤섞인 자리도 가지를 따라 넣는다.
TEST(PlantGraftJoining_SortsThePlacesOfABranch) {
    GraftBed bed;
    const PlantGraft grafts[] = {GraftAt(Trunk, 2, 0.5f), GraftAt(Trunk, 0, 0.75f),
                                 GraftAt(Trunk, 0, 0.25f)};
    REQUIRE(bed.Joins(grafts));
    REQUIRE(bed.result.branches[Trunk].pointCount == 7);
    for (usize at = 1; at < 7; ++at) {
        CHECK(bed.PointOf(Trunk, at).position.z > bed.PointOf(Trunk, at - 1).position.z);
    }

    // 나무의 차례는 자리의 차례다.
    CHECK(IsNearTo(bed.PointOf(FirstNew, 0).position.z, 250.0f));
    CHECK(IsNearTo(bed.PointOf(FirstNew + 3, 0).position.z, 75.0f));
    CHECK(IsNearTo(bed.PointOf(FirstNew + 6, 0).position.z, 25.0f));
}

// 줄기가 아닌 가지의 첫 마디에서는 부모의 점에 붙지 않는다.
TEST(PlantGraftJoining_KeepsOffTheParentsPoint) {
    GraftBed bed;
    PlantBudGrowth& second = bed.host.skeleton.growth[4];
    second.meristem.daVinci = 3.0f;
    second.meristem.parentDot = 0.5f;
    second.meristem.degradation = 0.75f;
    const PlantGraft grafts[] = {GraftAt(Low, 0, 0.0f), GraftAt(Low, 0, 0.005f),
                                 GraftAt(Low, 0, 0.5f)};
    REQUIRE(bed.Joins(grafts));
    REQUIRE(bed.result.branches[Low].pointCount == 5);
    CHECK(bed.placed[0].point == bed.placed[1].point && bed.placed[0].point == 8);
    CHECK(IsNearTo(bed.PointOf(Low, 1).position, Vec3(0.5f, 0.0f, 100.0f)));
    // 굵기는 부모의 점이 아니라 가지의 시작 굵기에서 간다.
    const float base = BranchBaseRadius(bed.host.skeleton, bed.host.tree, Low);
    CHECK(IsNearTo(bed.PointOf(Low, 2).radius, (base + 2.0f) / 2.0f, 1.0e-4f));
    CHECK(bed.BudOf(Low, 1).meristem.parentDot == 0.5f &&
          bed.BudOf(Low, 2).meristem.degradation == 0.75f);
    // 둘째 점의 3에 그 점보다 끝 쪽과 그 점에 붙은 나무의 몫(하나에 2)이 더해진다.
    CHECK(bed.BudOf(Low, 3).meristem.daVinci == 3.0f);
    CHECK(bed.BudOf(Low, 2).meristem.daVinci == 5.0f);
    CHECK(bed.BudOf(Low, 1).meristem.daVinci == 9.0f);
    for (usize at = FirstNew; at < bed.result.branches.Size(); at += 3) {
        CHECK(bed.result.branches[at].parentNumber == 2);
    }
}

// 돌리고 늘인 자리, 길이, 번호의 손계산이다.
TEST(PlantGraftJoining_TransformsTheGraft) {
    GraftBed bed;
    const PlantGraft grafts[] = {GraftAt(Trunk, 1, 0.5f, 0.5f, TurnToX)};
    REQUIRE(bed.Joins(grafts));
    REQUIRE(bed.result.branches.Size() == FirstNew + 3);
    // +Z는 +X로, +X는 -Z로 간다.
    CHECK(IsNearTo(bed.PointOf(FirstNew, 0).position, Vec3(0.0f, 0.0f, 150.0f)));
    CHECK(IsNearTo(bed.PointOf(FirstNew, 1).position, Vec3(50.0f, 0.0f, 150.0f)));
    CHECK(IsNearTo(bed.PointOf(FirstNew, 2).position, Vec3(100.0f, 0.0f, 150.0f)));
    CHECK(IsNearTo(bed.PointOf(FirstNew + 2, 1).position, Vec3(0.0f, 0.0f, 125.0f)));
    CHECK(IsNearTo(bed.PointOf(FirstNew + 1, 1).position, Vec3(50.0f, 20.0f, 150.0f)));
    CHECK(IsNearTo(bed.PointOf(FirstNew, 2).lengthFromRoot, 250.0f) &&
          IsNearTo(bed.PointOf(FirstNew, 2).lengthFromSeed, 250.0f));
    CHECK(IsNearTo(bed.PointOf(FirstNew + 1, 1).lengthFromRoot, 220.0f));
    // 첫 점에서 난 곁가지도 붙는 점에서 난다.
    CHECK(bed.result.PointsOf(bed.result.branches[FirstNew + 2])[0] == bed.placed[0].point);
    const PlantBranch& trunk = bed.result.branches[FirstNew];
    // 붙은 점이 끝에 가까운 가지가 먼저다.
    const PlantBranch& side = bed.result.branches[FirstNew + 1];
    CHECK(trunk.number == 5 && trunk.parentNumber == 1 && trunk.plantNumber == 1 &&
          trunk.generation == 2 && trunk.plantAge == 0);
    CHECK(side.number == 6 && side.parentNumber == 5 && side.generation == 3);
    CHECK(bed.result.nextBranchNumber == 8);
}

// 씨앗에서 잰 길이는 씨앗에서 잰 것끼리 잇는다.
TEST(PlantGraftJoining_KeepsTheTwoLengthsApart) {
    GraftBed bed;
    for (PlantPoint& point : bed.host.skeleton.points) {
        point.lengthFromSeed += 1000.0f;
    }

    for (PlantPoint& point : bed.twig.skeleton.points) {
        point.lengthFromSeed += 500.0f;
    }

    const PlantGraft grafts[] = {GraftAt(Trunk, 1, 0.0f)};
    REQUIRE(bed.Joins(grafts));
    CHECK(IsNearTo(bed.PointOf(FirstNew, 1).lengthFromRoot, 200.0f));
    CHECK(IsNearTo(bed.PointOf(FirstNew, 1).lengthFromSeed, 1200.0f));
}

TEST(PlantGraftJoining_MatchesTheRadius) {
    GraftBed bed;
    const PlantGraft grafts[] = {GraftAt(Trunk, 1, 0.0f, 0.5f)};
    // 붙는 점의 굵기는 3, 작은 나무의 첫 점은 2다.
    for (const float match : {0.0f, 0.5f, 1.0f}) {
        REQUIRE(bed.Joins(grafts, match));
        const float factor = math::Lerp(0.5f, 1.5f, match);
        CHECK(IsNearTo(bed.PointOf(FirstNew, 1).radius, factor, 1.0e-4f) &&
              IsNearTo(bed.PointOf(FirstNew, 2).radius, 0.5f * factor, 1.0e-4f));
        CHECK(bed.PointOf(Trunk, 1).radius == 3.0f);
    }

    bed.twig.skeleton.points[0].radius = 0.0f;
    REQUIRE(bed.Joins(grafts));
    CHECK(IsNearTo(bed.PointOf(FirstNew, 1).radius, 0.5f, 1.0e-4f));
}

// 끝의 첫 나무는 가지를 잇고 나머지는 새 가지다. 길어진 만큼 덜 가늘어진다.
TEST(PlantGraftJoining_ContinuesTheTip) {
    GraftBed bed;
    const PlantGraft grafts[] = {GraftAt(Trunk, 2, 1.0f, 0.5f), GraftAt(Trunk, 2, 1.0f)};
    REQUIRE(bed.Joins(grafts, 0.0f));
    REQUIRE(bed.result.branches[Trunk].pointCount == 6 &&
            bed.result.branches.Size() == FirstNew + 2 + 3);
    CHECK(IsNearTo(bed.PointOf(Trunk, 5).position, Vec3(0.0f, 0.0f, 400.0f)));
    // 길이 300에서 4가 1이 되던 것이 400을 가면서 1이 된다: 끝은 4 - 3 * 3/4.
    CHECK(bed.PointOf(Trunk, 0).radius == 4.0f);
    CHECK(IsNearTo(bed.PointOf(Trunk, 3).radius, 1.75f, 1.0e-4f));
    CHECK(IsNearTo(bed.PointOf(Trunk, 1).radius, 3.25f, 1.0e-4f));
    CHECK(IsNearTo(bed.PointOf(Trunk, 4).radius, 1.75f / 2.0f, 1.0e-4f));
    // 다른 가지는 그대로다.
    CHECK(bed.PointOf(Low, 2).radius == 1.0f);

    // 이은 나무의 곁가지는 이은 가지에서 난다.
    const PlantBranch& side = bed.result.branches[FirstNew];
    CHECK(side.parentNumber == 1 && side.generation == 2 && side.number == 5);
    const PlantBranch& second = bed.result.branches[FirstNew + 2];
    CHECK(second.parentNumber == 1 && second.generation == 2 && second.number == 7);
    CHECK(bed.result.branches[FirstNew + 3].parentNumber == 7);
    CHECK(bed.result.nextBranchNumber == 10);
    CHECK(HasDistinctKeys(bed.result));

    const PlantBudGrowth& joint = bed.BudOf(Trunk, 3);
    CHECK(joint.status.isTriggered && !joint.status.isDormant && joint.status.numTriggered == 2);
    // 이은 줄기는 제 각을 지니고, 곁가지와 새 가지는 다시 잰다.
    CHECK(bed.BudOf(Trunk, 4).meristem.parentDot == 0.25f);
    CHECK(bed.BudOf(FirstNew, 1).meristem.parentDot == 0.25f &&
          bed.BudOf(FirstNew + 1, 1).meristem.parentDot == 1.0f &&
          bed.BudOf(FirstNew + 2, 1).meristem.parentDot == 1.0f);
    CHECK(bed.BudOf(Trunk, 4).development.generation == 1 &&
          bed.BudOf(Trunk, 4).development.branchAge == joint.development.branchAge);
}

TEST(PlantGraftJoining_ContinuesOddTips) {
    {
        // 끝이 더 굵은 가지는 그대로 둔다.
        GraftBed bed;
        bed.host.skeleton.points[3].radius = 5.0f;
        const PlantGraft grafts[] = {GraftAt(Trunk, 2, 1.0f)};
        REQUIRE(bed.Joins(grafts));
        CHECK(bed.PointOf(Trunk, 3).radius == 5.0f && bed.PointOf(Trunk, 1).radius == 3.0f);
        CHECK(IsNearTo(bed.PointOf(Trunk, 4).radius, 2.5f, 1.0e-4f));
    }

    {
        // 굵기가 없는 가지의 끝은 작은 나무의 굵기가 된다.
        GraftBed bed;
        for (PlantPoint& point : bed.host.skeleton.points) {
            point.radius = 0.0f;
        }

        const PlantGraft grafts[] = {GraftAt(Trunk, 2, 1.0f, 0.5f)};
        REQUIRE(bed.Joins(grafts));
        CHECK(bed.PointOf(Trunk, 3).radius == 1.0f && bed.PointOf(Trunk, 4).radius == 0.5f);
    }

    {
        // 점이 둘인 가지다. 첫 점은 부모의 것이라 그대로다.
        GraftBed bed;
        const PlantGraft grafts[] = {GraftAt(High, 0, 1.0f)};
        REQUIRE(bed.Joins(grafts));
        CHECK(bed.result.branches[High].pointCount == 4 && bed.PointOf(High, 0).radius == 2.0f);
        CHECK(bed.result.branches[FirstNew].generation == 3 &&
              bed.BudOf(High, 2).development.generation == 2);
    }

    {
        // 모든 점이 한 자리다.
        GraftBed bed;
        for (PlantSkeleton* skeleton : {&bed.host.skeleton, &bed.twig.skeleton}) {
            for (PlantPoint& point : skeleton->points) {
                point.position = Vec3();
            }
        }

        const PlantGraft grafts[] = {GraftAt(Trunk, 2, 1.0f)};
        REQUIRE(bed.Joins(grafts));
        CHECK(bed.PointOf(Trunk, 3).radius == 1.0f);
    }
}

// 성장 자료의 표를 줄마다 본다.
TEST(PlantGraftJoining_MovesTheGrowth) {
    GraftBed bed;
    PlantBudGrowth& wise = bed.twig.skeleton.growth[1];
    wise.directions = {.apical = Vec3(0.0f, 0.0f, 1.0f),
                       .axillary = Vec3(1.0f, 0.0f, 0.0f),
                       .lightOptimal = Vec3(0.0f, 0.0f, 1.0f),
                       .lightSuboptimal = Vec3(1.0f, 0.0f, 0.0f),
                       .guide = Vec3(0.0f, 0.0f, 1.0f),
                       .up = Vec3(0.0f, 1.0f, 0.0f)};
    wise.hormones.ethylene = 0.5f;
    wise.seedRadius = 4.0f;
    wise.seedRadiusRatio = 0.5f;
    wise.development.relativeBudAge = 6;
    wise.status.isApicalMeristem = true;
    // 나이는 가장 오래된 눈인 첫 점에서 온다.
    for (usize at = 1; at < bed.twig.skeleton.growth.Size(); ++at) {
        bed.twig.skeleton.growth[at].development.budAge = 2;
    }

    const PlantGraft grafts[] = {GraftAt(Trunk, 1, 0.0f, 1.0f, TurnToX)};
    REQUIRE(bed.Joins(grafts));
    const PlantBudGrowth& bud = bed.BudOf(FirstNew, 1);
    CHECK(IsNearTo(bud.directions.apical, Vec3(1.0f, 0.0f, 0.0f)) &&
          IsNearTo(bud.directions.axillary, Vec3(0.0f, 0.0f, -1.0f)) &&
          IsNearTo(bud.directions.guide, Vec3(1.0f, 0.0f, 0.0f)) &&
          IsNearTo(bud.directions.up, Vec3(0.0f, 1.0f, 0.0f)));
    CHECK(bud.directions.lightOptimal == Vec3(0.0f, 0.0f, 1.0f) &&
          bud.directions.lightSuboptimal == Vec3(1.0f, 0.0f, 0.0f));
    CHECK(bud.hormones.ethylene == 0.5f && bud.meristem.degradation == 0.125f);
    CHECK(bud.development.generation == 2 && bud.development.budAge == 2 &&
          bud.development.branchAge == 9 && bud.development.relativeBudAge == 6);
    CHECK(bud.development.ageSenescence == 0 && bud.development.lightSenescence == 0);
    CHECK(IsNearTo(bud.seedRadius, 6.0f, 1.0e-4f) && bud.seedRadiusRatio == 0.5f);
    CHECK(bud.status.isApicalMeristem && bud.status.isDormant);
    // 붙는 점의 apical은 +Z다.
    CHECK(IsNearTo(bud.meristem.parentDot, 0.0f, 1.0e-4f));
    CHECK(bed.BudOf(FirstNew, 2).meristem.parentDot == 0.25f);

    // 나무는 세 해 늙는다. 가지의 나이는 그대로다.
    for (usize at = 0; at < 8; ++at) {
        CHECK(bed.result.growth[at].development.budAge == 7);
        CHECK(bed.result.growth[at].development.branchAge ==
              bed.host.skeleton.growth[at].development.branchAge);
    }

    CHECK(bed.result.branches[Trunk].plantAge == 7);
    // 붙는 점은 다시 싹트지 않는다.
    CHECK(bed.BudOf(Trunk, 1).status.isTriggered && !bed.BudOf(Trunk, 1).status.isDormant);
    // 작은 나무의 첫 점에서 줄기와 곁가지가 갈라진다.
    CHECK(bed.BudOf(Trunk, 0).meristem.daVinci == 3.0f &&
          bed.BudOf(Trunk, 1).meristem.daVinci == 3.0f &&
          bed.BudOf(Trunk, 2).meristem.daVinci == 1.0f);
    CHECK(HasDistinctKeys(bed.result));
}

// 여럿을 붙여도 가장 오래 자란 것만큼만 늙고, 붙지 않은 식물은 그대로다.
TEST(PlantGraftJoining_AgesOnlyThePlantOnce) {
    GraftBed bed(false);
    const uint32 other[] = {AddPoint(bed.host.skeleton, Vec3(900.0f, 0.0f, 0.0f)),
                            AddPoint(bed.host.skeleton, Vec3(900.0f, 0.0f, 50.0f))};
    AddBranch(bed.host.skeleton, 9, 0, 9, 1, other);
    FillGrowth(bed.host.skeleton, 1, 4);
    FillGrowth(bed.twig.skeleton, 5000, 3);
    bed.Finish();
    const PlantGraft grafts[] = {GraftAt(Trunk, 0, 0.5f), GraftAt(Low, 1, 0.5f),
                                 GraftAt(3, 0, 1.0f)};
    REQUIRE(bed.Joins(grafts));
    CHECK(bed.result.growth[0].development.budAge == 7 &&
          bed.result.growth[7].development.budAge == 7);
    CHECK(bed.result.growth[other[0]].development.budAge == 4 &&
          bed.result.growth[other[1]].meristem.daVinci == 1.0f);
    CHECK(bed.result.branches[Trunk].plantAge == 7 && bed.result.branches[4].plantAge == 4);
    // 새로 넣은 점도 그 식물의 것이다.
    CHECK(bed.result.growth[bed.placed[0].point].development.budAge == 7);
    // 가지의 가지에 붙은 것까지 뿌리에 모인다: 나무 셋의 둘씩.
    CHECK(bed.BudOf(Trunk, 0).meristem.daVinci == 7.0f);
}

// 성장 자료가 없으면 키도 없다.
TEST(PlantGraftJoining_JoinsBareSkeletons) {
    GraftBed bed(false);
    const PlantGraft grafts[] = {GraftAt(Trunk, 0, 0.5f), GraftAt(Trunk, 2, 1.0f)};
    REQUIRE(bed.Joins(grafts));
    CHECK(bed.result.growth.IsEmpty() && bed.result.points.Size() == 8 + 1 + 2 * 4);
    for (const PlantBranch& branch : bed.result.branches) {
        CHECK(branch.key == 0 && branch.plantAge == 0);
    }
}

// 이어 붙여도, 한 점에 여럿이 붙어도 키가 겹치지 않는다.
TEST(PlantGraftJoining_KeysStayDistinctWhenChained) {
    GraftBed bed;
    const PlantGraft grafts[] = {GraftAt(Trunk, 1, 0.5f), GraftAt(Trunk, 1, 0.5f),
                                 GraftAt(Trunk, 1, 0.0f), GraftAt(Low, 1, 1.0f)};
    REQUIRE(bed.Joins(grafts));
    CHECK(HasDistinctKeys(bed.result));
    PlantSkeleton first(TestAllocator());
    REQUIRE(first.CopyFrom(bed.result));
    bed.host.skeleton = Move(first);
    bed.Finish();
    // 둘째 번에는 앞에서 넣은 점이 마디를 둘로 나눴다.
    const PlantGraft again[] = {GraftAt(Trunk, 1, 1.0f), GraftAt(Trunk, 1, 0.0f),
                                GraftAt(Trunk, 1, 0.5f)};
    REQUIRE(bed.Joins(again));
    CHECK(HasDistinctKeys(bed.result));
}

// 앞 노드에서 붙인 나무와 일부만 같은 나무를 같은 점에 붙인다: 줄기의 첫 마디에 점을 더 넣은 것.
TEST(PlantGraftJoining_KeysOfRelatedPlantsStayDistinct) {
    GraftBed bed;
    const PlantGraft grafts[] = {GraftAt(Trunk, 1, 0.0f)};
    REQUIRE(bed.Joins(grafts));
    PlantSkeleton first(TestAllocator());
    REQUIRE(first.CopyFrom(bed.result));
    bed.host.skeleton = Move(first);
    PlantSkeleton& twig = bed.twig.skeleton;
    const uint32 more = AddPoint(twig, Vec3(10.0f, 0.0f, 55.0f), 1.5f, 57.0f);
    PlantBudGrowth bud = twig.growth[0];
    bud.key = 9999;
    REQUIRE(twig.growth.TryPushBack(bud));
    Array<uint32> points(TestAllocator());
    REQUIRE(points.TryPushBack(uint32{twig.branchPoints[0]}) && points.TryPushBack(more));
    for (usize at = 1; at < twig.branchPoints.Size(); ++at) {
        REQUIRE(points.TryPushBack(uint32{twig.branchPoints[at]}));
    }

    twig.branchPoints = Move(points);
    ++twig.branches[0].pointCount;
    ++twig.branches[1].firstPoint;
    ++twig.branches[2].firstPoint;
    bed.Finish();
    REQUIRE(bed.Joins(grafts));
    CHECK(HasDistinctKeys(bed.result));
}

// 길이가 0인 마디와 아주 짧은 마디의 자리에도 붙는다. 굵기가 0인 점에는 제 굵기로 붙는다.
TEST(PlantGraftJoining_JoinsAtOddSegments) {
    GraftBed bed;
    bed.host.skeleton.points[2].position = bed.host.skeleton.points[1].position;
    bed.host.skeleton.points[2].radius = 0.0f;
    bed.host.skeleton.points[1].radius = 0.0f;
    bed.host.skeleton.points[3].position =
        bed.host.skeleton.points[2].position + Vec3(0.0f, 0.0f, 0.001f);
    const PlantGraft grafts[] = {GraftAt(Trunk, 1, 0.5f, 0.5f), GraftAt(Trunk, 2, 0.5f)};
    REQUIRE(bed.Joins(grafts));
    REQUIRE(bed.result.branches[Trunk].pointCount == 6);
    CHECK(bed.PointOf(Trunk, 2).position == bed.PointOf(Trunk, 1).position);
    CHECK(bed.PointOf(FirstNew, 1).radius == 0.5f);
}

// 번호가 끝에 이르면 돌아가지 않고 한도라고 알린다.
TEST(PlantGraftJoining_StopsWhenTheNumbersRunOut) {
    for (const bool isBud : {true, false}) {
        GraftBed bed;
        uint32& next = isBud ? bed.host.skeleton.nextBudNumber : bed.host.skeleton.nextBranchNumber;
        next = 0xfffffffe;
        bed.Finish();
        Array<PlantGraft> grafts(TestAllocator());
        REQUIRE(grafts.TryPushBack(GraftAt(Trunk, 1, 0.0f)));
        CHECK(bed.Join(grafts).Error() == ErrorCode::CapacityExceeded);
    }
}

// 다른 점에 붙은 것은 하나를 빼도 그대로다.
TEST(PlantGraftJoining_KeysDoNotFollowOtherPlaces) {
    GraftBed bed;
    const PlantGraft grafts[] = {GraftAt(Trunk, 0, 0.5f), GraftAt(Low, 1, 0.5f)};
    REQUIRE(bed.Joins(grafts));
    const uint64 trunk = bed.result.branches[FirstNew + 3].key;
    const uint64 bud = bed.BudOf(FirstNew + 3, 2).key;
    REQUIRE(bed.Joins(Span<const PlantGraft>(&grafts[1], 1)));
    CHECK(bed.result.branches[FirstNew].key == trunk && bed.BudOf(FirstNew, 2).key == bud);
}

} // namespace rocks::test::plant_graft_joining
