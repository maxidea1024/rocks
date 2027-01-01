// 한 해 안의 계산마다의 시험이다: 휨, 부러짐, 잇기, 땅, 쇠퇴, 잎(Docs/Design/Foliage 16.5, 16.6절).
#include "../Private/Growth/PlantGrowthState.h"
#include "../Private/Growth/PlantLeafing.h"
#include "PlantGrowingTestSupport.h"

#include <Base/InitializerList.h>
#include <PlantGraphTools/Edits/PlantSkeletonEdits.h>

namespace rocks::test::plant_growing {

namespace {

// years년 키운 식물의 상태다.
void GrowState(const PlantGrowerSettings& settings, PlantGrowthState& state) noexcept {
    PlantSkeleton skeleton(TestAllocator());
    PlantSeed(skeleton);
    Grow(settings, skeleton);
    REQUIRE(state.Load(skeleton));
}

// 줄기에 마주 난 가지 둘이 수평으로 뻗은 식물의 설정이다.
PlantGrowerSettings CrossSettings(int32 years) noexcept {
    PlantGrowerSettings settings = PlainSettings();
    GrowAllSides(settings);
    settings.growth.maxGeneration = 2;
    settings.trunkPhyllotaxy.type = PlantPhyllotaxyType::Decussate;
    settings.trunkPhyllotaxy.axilAngle = 0.0f;
    settings.growthCycles = years;
    return settings;
}

PlantGrowthStep StepOf(const PlantGrowerSettings& settings, PlantGrowthState& state) noexcept {
    return {settings, PlantRandom(settings.randomSeed), state};
}

void TurnBud(GrowingBud& bud, const Vec3& apical) noexcept {
    PlantBudDirections& ways = bud.growth.directions;
    const Quat turn = TurnBetween(ways.apical, apical);
    ways.apical = apical;
    ways.axillary = turn.RotateVector(ways.axillary);
    ways.up = turn.RotateVector(ways.up);
}

uint32 BranchWithNumber(const PlantGrowthState& state, uint32 number) noexcept {
    for (uint32 at = 0; at < state.branches.Size(); ++at) {
        if (state.branches[at].number == number) {
            return at;
        }
    }

    return NoPlantIndex;
}

bool HasBranch(const PlantSkeleton& skeleton, uint32 number) noexcept {
    bool isFound = false;
    for (const PlantBranch& branch : skeleton.branches) {
        isFound |= branch.number == number;
    }

    return isFound;
}

} // namespace

// 짐 (0.0025 × 100) × 9.8 × 0.5에 길이 0.25m이면 처짐이 0.035944m, 휘는 각이 asin(0.14378)이다.
TEST(PlantGrowth_BranchBendsByTheFormula) {
    PlantGrowerSettings settings = CrossSettings(2);
    PlantGrowthState state(TestAllocator());
    GrowState(settings, state);
    REQUIRE(state.branches.Size() == 3);
    for (GrowingBud& bud : state.buds) {
        bud.isInput = false;
        bud.isThickened = true;
        bud.point.radius = 1.0f;
    }

    state.buds[0].point.radius = 5.0f;
    settings.gravity.force = 9.8f;
    settings.gravity.cellWeight = 100.0f;
    settings.gravity.foliageWeight = 0.0f;
    REQUIRE(BendPlantBranches(StepOf(settings, state)));
    for (usize at = 1; at < 3; ++at) {
        const GrowingBud& tip = state.buds[state.branches[at].first];
        CHECK(NearlyEqual(tip.growth.directions.apical.z, -0.14378f, 1.0e-4f));
        CHECK(NearlyEqual(tip.point.position.Length(), 25.0f, 1.0e-4f));
        CHECK(NearlyEqual(Dot(tip.growth.directions.apical, tip.growth.directions.up), 0.0f,
                          1.0e-5f));
    }

    // 곧게 선 줄기는 휘지 않는다.
    CHECK(state.buds[1].point.position == Vec3(0.0f, 0.0f, 25.0f));

    // 올해 굵어지지 않은 점에서는 휘지 않는다.
    PlantGrowthState still(TestAllocator());
    GrowState(CrossSettings(2), still);
    const Vec3 before = still.buds[still.branches[1].first].point.position;
    REQUIRE(BendPlantBranches(StepOf(settings, still)));
    CHECK(still.buds[still.branches[1].first].point.position == before);
}

// 가지의 무게가 붙은 줄기에 쌓인다. 줄기가 휘면 가지가 붙은 채로 따라간다.
TEST(PlantGrowth_BranchWeightBendsTheTrunk) {
    PlantGrowerSettings settings = CrossSettings(3);
    float heights[2] = {};
    for (const bool hasBranches : {false, true}) {
        PlantGrowthState state(TestAllocator());
        GrowState(settings, state);
        // 줄기를 기울인다.
        const Quat lean = TurnAbout(Vec3(0.0f, 1.0f, 0.0f), 0.5f);
        for (GrowingBud& bud : state.buds) {
            bud.point.position = lean.RotateVector(bud.point.position);
            bud.isThickened = true;
            bud.isInput = false;
            const bool isBranch = !state.BranchOf(bud).IsTrunk();
            bud.point.radius = isBranch ? (hasBranches ? 3.0f : 0.0f) : 5.0f;
        }

        settings.gravity.force = 9.8f;
        settings.gravity.cellWeight = 20.0f;
        REQUIRE(BendPlantBranches(StepOf(settings, state)));
        heights[hasBranches ? 1 : 0] = state.buds[state.branches[0].last].point.position.z;
        for (const GrowingBud& bud : state.buds) {
            if (bud.previous != NoPlantIndex) {
                const float length =
                    Distance(bud.point.position, state.buds[bud.previous].point.position);
                CHECK(NearlyEqual(length, 25.0f, 1.0e-3f));
            }
        }
    }

    CHECK(heights[1] < heights[0] - 0.1f);
}

TEST(PlantGrowth_LongTreesKeepEveryLength) {
    PlantGrowerSettings settings(TestAllocator());
    settings.growthCycles = 18;
    settings.gravity.foliageWeight = 0.3f;
    settings.gravity.breakThreshold = 1.0f;
    for (const PlantGroundContact contact :
         {PlantGroundContact::Remove, PlantGroundContact::Lie, PlantGroundContact::Ignore}) {
        settings.gravity.groundContact = contact;
        PlantGrowthState state(TestAllocator());
        GrowState(settings, state);
        float lowest = 0.0f;
        for (const GrowingBud& bud : state.buds) {
            lowest = math::Min(lowest, bud.point.position.z);
            if (bud.previous != NoPlantIndex) {
                const GrowingBud& before = state.buds[bud.previous];
                const float length = Distance(bud.point.position, before.point.position);
                CHECK(NearlyEqual(length, bud.point.lengthFromRoot - before.point.lengthFromRoot,
                                  0.02f));
            }
        }

        // 눕거나 없어지면 땅 밑에 남는 것은 마지막 해에 휜 만큼뿐이다.
        CHECK((contact == PlantGroundContact::Ignore) == (lowest < -25.0f));
    }
}

TEST(PlantGrowth_ForkBreaksPastTheThreshold) {
    for (const float threshold : {0.33f, 0.5f}) {
        PlantGrowerSettings settings = CrossSettings(2);
        PlantGrowthState state(TestAllocator());
        GrowState(settings, state);
        settings.gravity.breakThreshold = threshold;
        // 처음에는 직각(0)이었고 0.4만큼 내려갔다.
        TurnBud(state.buds[state.branches[1].first], Vec3(math::Sqrt(1.0f - 0.16f), 0.0f, -0.4f));
        const uint32 number = state.branches[1].number;
        REQUIRE(BreakPlantBranches(StepOf(settings, state)));
        CHECK((BranchWithNumber(state, number) == NoPlantIndex) == (threshold < 0.4f));
        CHECK(state.branches.Size() == (threshold < 0.4f ? 2u : 3u));
        // 가지가 떨어진 자리의 줄기는 그대로 자란다.
        CHECK(!state.buds[0].growth.status.isBroken);
    }
}

// 줄기가 가운데서 부러지면 부러진 끝에 붙은 마지막 가지가 잇는다.
TEST(PlantGrowth_LastBranchTakesOverABrokenTip) {
    const PlantGrowerSettings settings = CrossSettings(3);
    PlantGrowthState state(TestAllocator());
    GrowState(settings, state);
    // 줄기의 점 넷, 첫 점과 둘째 점에 가지가 둘씩이다.
    REQUIRE(state.branches.Size() == 5);
    const uint32 second = state.buds[state.branches[0].first].next;
    const uint32 third = state.buds[second].next;
    uint32 heir = 0;
    for (uint32 at = 1; at < 5; ++at) {
        heir = state.branches[at].attach == second ? at : heir;
    }

    REQUIRE(heir != 0);
    const uint32 heirBud = state.buds[state.branches[heir].first].point.budNumber;
    const uint32 heirNumber = state.branches[heir].number;
    TurnBud(state.buds[third], Vec3(1.0f, 0.0f, 0.0f));
    REQUIRE(BreakPlantBranches(StepOf(settings, state)));
    REQUIRE(state.branches.Size() == 4);
    CHECK(BranchWithNumber(state, heirNumber) == NoPlantIndex);
    const GrowingBud& tip = state.buds[state.branches[0].last];
    CHECK(tip.point.budNumber == heirBud);
    CHECK(!state.buds[tip.previous].growth.status.isBrokenTip);
    // 줄기에 세대 2의 눈이 섞인다. 줄기에서의 길이는 마지막 세대 1의 눈에서 잰다.
    CHECK(tip.growth.development.generation == 2);
    CHECK(NearlyEqual(tip.LengthFromTrunk(), 25.0f, 1.0e-4f));
    CHECK(NearlyEqual(Dot(tip.growth.directions.up, tip.growth.directions.apical), 0.0f, 1.0e-5f));
    PlantSkeleton saved(TestAllocator());
    REQUIRE(state.Save(saved));
    CHECK(KeepsRules(saved));

    // 이은 가지는 줄기와 직각이지만 그 뒤로 휘지 않았으면 이듬해에도 부러지지 않는다.
    PlantGrowthState next(TestAllocator());
    REQUIRE(next.Load(saved));
    REQUIRE(BreakPlantBranches(StepOf(settings, next)));
    CHECK(next.branches.Size() == 4);
    CHECK(next.buds[next.branches[0].last].point.budNumber == heirBud);
    // 난 때보다 벌어지면 부러진다.
    GrowingBud& joined = next.buds[next.branches[0].last];
    TurnBud(joined, Vec3(0.0f, 0.0f, -1.0f));
    REQUIRE(BreakPlantBranches(StepOf(settings, next)));
    CHECK(next.buds[next.branches[0].last].point.budNumber != heirBud);
}

// 곁가지는 섞은 빛의 방향을 길이 1로 맞춰 따르고, 끝은 섞은 그대로 따른다.
TEST(PlantGrowth_SidesFollowTheWholeLight) {
    PlantGrowerSettings settings = CrossSettings(1);
    settings.trunkPhototropism.apical = 0.5f;
    settings.trunkPhototropism.axillary = 0.5f;
    settings.trunkPhototropism.apicalBias = 0.5f;
    settings.trunkPhototropism.axillaryBias = 0.5f;
    PlantGrowthState state(TestAllocator());
    GrowState(settings, state);
    REQUIRE(state.buds.Size() == 2);
    state.buds[0].growth.status.isDormant = true;
    for (GrowingBud& bud : state.buds) {
        bud.growth.directions.apical = Vec3(0.0f, 0.0f, 1.0f);
        bud.growth.directions.axillary = Vec3(1.0f, 0.0f, 0.0f);
        bud.growth.directions.up = Vec3(0.0f, 1.0f, 0.0f);
        bud.growth.directions.lightOptimal = Vec3(0.0f, 0.0f, 1.0f);
        bud.growth.directions.lightSuboptimal = Vec3(0.0f, 1.0f, 0.0f);
    }

    REQUIRE(SproutPlantBuds(StepOf(settings, state)));
    const Vec3 light = Vec3(0.0f, 0.5f, 0.5f);
    const Vec3 tip = (Vec3(0.0f, 0.0f, 1.0f) + light).NormalizedOr(Vec3());
    CHECK(NearlyEqual(state.buds[state.branches[0].last].growth.directions.apical, tip, 1.0e-5f));
    REQUIRE(state.branches.Size() == 3);
    const Vec3 side = (Vec3(1.0f, 0.0f, 0.0f) + light.NormalizedOr(Vec3())).NormalizedOr(Vec3());
    CHECK(NearlyEqual(state.buds[state.branches[1].first].growth.directions.apical, side, 1.0e-5f));
}

// 기본값인 0은 곧은 아래를 보는 곁눈도 막지 않는다. 반올림으로 -1보다 조금 작아도 그렇다.
TEST(PlantGrowth_StraightDownBudsGrow) {
    const auto expectBranches = [](float minUpwardness, usize expected) noexcept {
        PlantGrowerSettings settings = CrossSettings(1);
        settings.gravity.minUpwardness = minUpwardness;
        PlantGrowthState state(TestAllocator());
        GrowState(settings, state);
        REQUIRE(state.buds.Size() == 2);
        state.buds[0].growth.status.isDormant = true;
        PlantBudDirections& ways = state.buds[0].growth.directions;
        ways.apical = Vec3(1.0f, 0.0f, 0.0f);
        ways.axillary = Vec3(0.0f, 0.0f, -1.0000002f);
        ways.up = Vec3(0.0f, 1.0f, 0.0f);
        REQUIRE(SproutPlantBuds(StepOf(settings, state)));
        CHECK(state.branches.Size() == expected);
    };
    expectBranches(0.0f, 3);
    expectBranches(0.1f, 1);
}

// 잎의 수에도 상한이 있고, 놓는 가운데 취소할 수 있다.
TEST(PlantGrowth_TooManyLeavesAreRefused) {
    PlantGrowerSettings settings = CrossSettings(4);
    PlantGrowthState state(TestAllocator());
    GrowState(settings, state);
    settings.foliage.density = 3;
    const Vec3 corners[] = {Vec3(), Vec3(1.0f, 0.0f, 0.0f), Vec3(0.0f, 1.0f, 0.0f)};
    const uint32 triangle[] = {0, 1, 2};
    PlantMesh mesh(TestAllocator());
    REQUIRE(mesh.Build(corners, triangle));
    Array<PlantShadowMesh> leaves(TestAllocator());
    REQUIRE(PlacePlantLeaves(StepOf(settings, state), mesh, leaves));
    const usize count = leaves.Size();
    REQUIRE(count > 3);
    leaves.Clear();
    CHECK(PlacePlantLeaves(StepOf(settings, state), mesh, leaves, {}, count));
    leaves.Clear();
    CHECK(PlacePlantLeaves(StepOf(settings, state), mesh, leaves, {}, count - 1).Error() ==
          ErrorCode::CapacityExceeded);
    auto cancel = CancelSource::Create(TestAllocator());
    REQUIRE(cancel);
    cancel.Value().Cancel();
    CHECK(PlacePlantLeaves(StepOf(settings, state), mesh, leaves, cancel.Value().Token()).Error() ==
          ErrorCode::Cancelled);
}

// 이을 가지가 없으면 살아 있는 가지가 붙은 눈까지 죽는다.
TEST(PlantGrowth_BrokenTipStopsDownToALivingBranch) {
    PlantGrowerSettings settings = CrossSettings(5);
    PlantGrowthState state(TestAllocator());
    GrowState(settings, state);
    Array<uint32> trunk(TestAllocator());
    for (uint32 at = state.branches[0].first; at != NoPlantIndex; at = state.buds[at].next) {
        (void)trunk.TryPushBack(at);
    }

    REQUIRE(trunk.Size() == 6);
    // 셋째 점 위의 가지를 모두 없앤다.
    for (GrowingBranch& branch : state.branches) {
        branch.isRemoved = !branch.IsTrunk() && branch.attach >= trunk[2];
    }

    REQUIRE(state.Compact());
    uint32 order[6] = {};
    usize count = 0;
    for (uint32 at = state.branches[0].first; at != NoPlantIndex; at = state.buds[at].next) {
        order[count++] = at;
    }

    TurnBud(state.buds[order[4]], Vec3(1.0f, 0.0f, 0.0f));
    REQUIRE(BreakPlantBranches(StepOf(settings, state)));
    const bool expected[] = {false, false, true, true};
    count = 0;
    for (uint32 at = state.branches[0].first; at != NoPlantIndex; at = state.buds[at].next) {
        REQUIRE(count < 4);
        CHECK(state.buds[at].growth.status.isBroken == expected[count]);
        CHECK(state.buds[at].growth.status.isInactive == expected[count]);
        ++count;
    }

    CHECK(count == 4);
}

// 땅은 식물의 밑동의 높이다.
TEST(PlantGrowth_GroundIsAtTheBaseOfThePlant) {
    const Vec3 place[] = {Vec3(0.0f, 0.0f, 500.0f)};
    PlantGrowerSettings settings = CrossSettings(2);
    PlantSkeleton skeleton(TestAllocator());
    PlantSeedsAt(skeleton, place);
    Grow(settings, skeleton);
    PlantGrowthState state(TestAllocator());
    REQUIRE(state.Load(skeleton));
    REQUIRE(state.branches.Size() == 3);
    GrowingBud& low = state.buds[state.branches[1].first];
    low.point.position.z = 499.0f;
    settings.gravity.groundContact = PlantGroundContact::Ignore;
    REQUIRE(BreakPlantBranches(StepOf(settings, state)));
    CHECK(state.branches.Size() == 3);
    settings.gravity.groundContact = PlantGroundContact::Remove;
    REQUIRE(BreakPlantBranches(StepOf(settings, state)));
    CHECK(state.branches.Size() == 2);
}

// 둘째 해에 난 가지가 나이 3에 늙고, 두 해를 더 버틴 뒤 떨어진다.
TEST(PlantGrowth_OldBranchesFallAfterTheirYears) {
    PlantGrowerSettings settings = CrossSettings(4);
    settings.isSenescent = true;
    settings.lightSenescence.threshold = 0.0f;
    settings.ageSenescence.resetOnResume = false;
    settings.ageSenescence.mode = PlantAgingMode::Fall;
    settings.ageSenescence.age = 3;
    settings.ageSenescence.minYears = 2;
    settings.ageSenescence.maxYears = 2;
    PlantSkeleton skeleton(TestAllocator());
    PlantSeed(skeleton);
    Grow(settings, skeleton);
    REQUIRE(HasBranch(skeleton, 2));
    const auto lengthOf = [&]() noexcept {
        uint32 count = 0;
        for (const PlantBranch& branch : skeleton.branches) {
            count = branch.number == 2 ? branch.pointCount : count;
        }

        return count;
    };
    const uint32 grown = lengthOf();
    CHECK(grown == 4);
    settings.growthCycles = 1;
    // 다섯째와 여섯째 해에는 멈춘 채로 있다.
    Grow(settings, skeleton);
    CHECK(lengthOf() == grown);
    Grow(settings, skeleton);
    CHECK(lengthOf() == grown);
    Grow(settings, skeleton);
    CHECK(!HasBranch(skeleton, 2));
    CHECK(skeleton.branches[0].IsTrunk() && skeleton.branches[0].pointCount == 8);
}

// 굵은 가지는 버틴다. 그래도 더 자라지는 않는다.
TEST(PlantGrowth_ThickBranchesAreRetained) {
    PlantGrowerSettings settings = CrossSettings(9);
    settings.isSenescent = true;
    settings.lightSenescence.threshold = 1.0f;
    settings.lightSenescence.minYears = 0;
    settings.lightSenescence.maxYears = 0;
    for (const float retention : {0.0f, 1.0f}) {
        settings.lightSenescence.retention = retention;
        PlantSkeleton skeleton(TestAllocator());
        PlantSeed(skeleton);
        Grow(settings, skeleton);
        // 난 이듬해에는 눈 나이가 1이라 쇠퇴하지 않고 한 마디 더 자란다.
        CHECK(HasBranch(skeleton, 2) == (retention > 0.5f));
        for (const PlantBranch& branch : skeleton.branches) {
            CHECK(branch.IsTrunk() || branch.pointCount <= 3);
        }
    }
}

TEST(PlantGrowth_DegradedBranchesBreak) {
    PlantGrowerSettings settings = CrossSettings(8);
    settings.isSenescent = true;
    settings.lightSenescence.threshold = 0.0f;
    settings.ageSenescence.age = 2;
    PlantSkeleton strong(TestAllocator());
    PlantSeed(strong);
    Grow(settings, strong);
    settings.ageSenescence.degradation = 1.0f;
    PlantSkeleton weak(TestAllocator());
    PlantSeed(weak);
    Grow(settings, weak);
    CHECK(HasBranch(strong, 2));
    CHECK(weak.branches.Size() < strong.branches.Size());
}

// 3년 된 줄기의 마디 셋에 하나씩이다. 크기는 에틸렌과 식물의 나이로 정한다.
TEST(PlantGrowth_LeavesSitAlongTheSegments) {
    PlantGrowerSettings settings = PlainSettings();
    settings.growthCycles = 3;
    PlantGrowthState state(TestAllocator());
    GrowState(settings, state);
    settings.trunkPhyllotaxy.type = PlantPhyllotaxyType::Alternate;
    settings.trunkPhyllotaxy.axilAngle = 90.0f;
    PlantMesh mesh(TestAllocator());
    Array<PlantShadowMesh> leaves(TestAllocator());
    settings.foliage.density = 0;
    REQUIRE(PlacePlantLeaves(StepOf(settings, state), mesh, leaves));
    CHECK(leaves.IsEmpty());

    settings.foliage.density = 2;
    REQUIRE(PlacePlantLeaves(StepOf(settings, state), mesh, leaves));
    REQUIRE(leaves.Size() == 6);
    const Vec3d side = leaves[0].placement.rotation.RotateVector(Vec3d(1.0, 0.0, 0.0));
    for (usize at = 0; at < 6; ++at) {
        const Transform3d& placement = leaves[at].placement;
        const double height = 12.5 * static_cast<double>(at + 1);
        CHECK(math::Abs(placement.translation.z - height) < 1.0e-3);
        // 줄기와 직각이고 반 바퀴씩 돈다. 잎의 앞면은 위를 본다.
        const Vec3d forward = placement.rotation.RotateVector(Vec3d(1.0, 0.0, 0.0));
        CHECK(math::Abs(Dot(forward, side) - (at % 2 == 0 ? 1.0 : -1.0)) < 1.0e-5);
        CHECK(placement.rotation.RotateVector(Vec3d(0.0, 0.0, 1.0)).z > 0.9999);
        CHECK(leaves[at].branch == 1);
    }

    // 맨 끝의 눈은 에틸렌이 0이라 0.2이고, 나이 3이면 2 ÷ 11만큼 컸다.
    CHECK(math::Abs(leaves[5].placement.scale.x - 0.2 * 2.0 / 11.0) < 1.0e-6);
    // 그 앞 마디의 눈은 0.15 ÷ 0.5만큼 0.8에 가깝다.
    CHECK(math::Abs(leaves[3].placement.scale.x - (0.2 + 0.6 * 0.3) * 2.0 / 11.0) < 1.0e-6);

    // 첫해의 식물에는 잎이 없다.
    state.branches[0].plantAge = 1;
    leaves.Clear();
    REQUIRE(PlacePlantLeaves(StepOf(settings, state), mesh, leaves));
    CHECK(leaves.IsEmpty());
}

TEST(PlantGrowth_ObstaclesShadeThePlant) {
    // 씨앗 위 1m에 놓인 넓은 지붕이다.
    PlantMesh roof(TestAllocator());
    const Vec3 corners[] = {Vec3(-500.0f, -500.0f, 0.0f), Vec3(500.0f, -500.0f, 0.0f),
                            Vec3(500.0f, 500.0f, 0.0f), Vec3(-500.0f, 500.0f, 0.0f)};
    const uint32 triangles[] = {0, 1, 2, 0, 2, 3};
    REQUIRE(roof.Build(corners, triangles));
    PlantObstacle obstacle;
    obstacle.mesh = &roof;
    obstacle.placement.translation = Vec3d(0.0, 0.0, 100.0);
    PlantGrowthInputs inputs;
    inputs.obstacles = Span<const PlantObstacle>(&obstacle, 1);
    PlantSkeleton shaded(TestAllocator());
    PlantSeed(shaded);
    REQUIRE(GrowPlants(PlainSettings(), inputs, shaded));
    PlantSkeleton open(TestAllocator());
    PlantSeed(open);
    Grow(PlainSettings(), open);
    CHECK(shaded.growth[0].light.available < open.growth[0].light.available * 0.7f);
}

// 고친 뒤에 이어 키워도 규칙을 지키고 번호를 다시 쓰지 않는다.
TEST(PlantGrowth_EditedPlantsKeepGrowing) {
    for (const PlantCarveBasis basis :
         {PlantCarveBasis::LengthFromRoot, PlantCarveBasis::FromBottom}) {
        PlantGrowerSettings settings = CrossSettings(5);
        settings.growth.maxGeneration = 3;
        PlantSkeleton skeleton(TestAllocator());
        PlantSeed(skeleton);
        Grow(settings, skeleton);
        PlantSkeletonTree tree(TestAllocator());
        PlantSkeletonFault fault = PlantSkeletonFault::None;
        REQUIRE(tree.Build(skeleton, fault));
        PlantCarveSettings carve;
        carve.basis = basis;
        carve.carve = 0.3f;
        REQUIRE(CarvePlant(carve, tree, skeleton));
        REQUIRE(KeepsRules(skeleton));
        const uint32 nextBud = skeleton.nextBudNumber;
        const usize count = skeleton.points.Size();
        Grow(settings, skeleton);
        CHECK(skeleton.points.Size() > count);
        CHECK(skeleton.nextBudNumber > nextBud);
        CHECK(skeleton.branches[0].plantAge == 10);
    }
}

TEST(PlantGrowth_TooManyBranchesAreRefused) {
    PlantGrowthState state(TestAllocator());
    GrowState(PlainSettings(), state);
    for (usize at = 1; at < PlantSkeletonTree::MaxBranches; ++at) {
        REQUIRE(state.AddBranch(0, 1));
    }

    CHECK(state.AddBranch(0, 1).Error() == ErrorCode::CapacityExceeded);
}

} // namespace rocks::test::plant_growing
