// 식물을 키우는 계산의 시험이다: 한 해의 결과, 설정마다의 몫, 이어 키우기(Docs/Design/Foliage
// 16.11절).
#include "PlantGrowingTestSupport.h"

#include <Base/InitializerList.h>

namespace rocks::test::plant_growing {

namespace {

// 설정이 모두 몫을 하는 식물이다. 갈라지고, 늙고, 그늘지고, 부러진다.
void UseEverything(PlantGrowerSettings& settings) noexcept {
    settings.growthCycles = 14;
    settings.growth.plantLength = 300.0f;
    settings.growth.branchLength = 200.0f;
    settings.growth.axillaryTrunkGrowth = 1.3f;
    settings.growth.axillaryBranchGrowth = 1.5f;
    settings.growth.seedRadiusEffect = 0.5f;
    settings.trunkPhyllotaxy.type = PlantPhyllotaxyType::Spiral;
    settings.trunkPhyllotaxy.additionalAngle = 10.0f;
    settings.isBranchPhyllotaxySame = false;
    settings.branchPhyllotaxy.type = PlantPhyllotaxyType::Whorled;
    settings.branchPhyllotaxy.minBuds = 1;
    settings.branchPhyllotaxy.maxBuds = 3;
    settings.isLeafPhyllotaxySame = false;
    settings.leafPhyllotaxy.type = PlantPhyllotaxyType::Whorled;
    settings.leafPhyllotaxy.minBuds = 2;
    settings.leafPhyllotaxy.maxBuds = 4;
    for (PlantBifurcationSettings* split :
         {&settings.trunkBifurcation, &settings.branchBifurcation}) {
        split->isEnabled = true;
        split->splitChance = 0.8f;
        split->cytokininBuildup = 0.6f;
        split->maxSplits = 3;
    }

    settings.isBranchAuxinSame = false;
    settings.isBranchPhototropismSame = false;
    settings.isBranchDirectionalSame = false;
    for (PlantAuxinSettings* auxin : {&settings.trunkAuxin, &settings.branchAuxin}) {
        auxin->falloff = 0.2f;
        auxin->apicalDominance = 0.1f;
        auxin->radicalAuxin = 0.06f;
    }

    for (PlantDirectionalSettings* random :
         {&settings.trunkDirectional, &settings.branchDirectional}) {
        random->apicalRandomAngle = 5.0f;
        random->axillaryRandomAngle = 5.0f;
        random->splitRandomAngle = 5.0f;
    }

    settings.foliage.density = 2;
    settings.foliage.startScale = 2.0f;
    settings.foliage.endScale = 4.0f;
    settings.ageSenescence.age = 9;
    settings.ageSenescence.degradation = 0.5f;
    settings.ageSenescence.retention = 0.85f;
    settings.lightSenescence.threshold = 0.45f;
    settings.lightSenescence.maxYears = 3;
    settings.lightSenescence.retention = 0.97f;
}

using ChangeSettings = void (*)(PlantGrowerSettings&) noexcept;

struct SettingChange {
    const char* name;
    ChangeSettings change;
    // change가 드러나게 바탕도 함께 바꾸는 것이다.
    ChangeSettings base = nullptr;
};

} // namespace

// 첫해에는 씨앗에서 마디 하나가 곧게 난다.
TEST(PlantGrowing_FirstYearGrowsOneSegment) {
    PlantSkeleton skeleton(TestAllocator());
    PlantSeed(skeleton);
    Grow(PlainSettings(), skeleton);
    REQUIRE(skeleton.points.Size() == 2);
    REQUIRE(skeleton.branches.Size() == 1);
    CHECK(skeleton.branches[0].plantAge == 1);
    CHECK(NearlyEqual(skeleton.points[1].position, Vec3(0.0f, 0.0f, 25.0f), 0.001f));
    CHECK(skeleton.points[1].lengthFromRoot == 25.0f);
    CHECK(skeleton.points[1].budNumber == 2);
    CHECK(skeleton.nextBudNumber == 3);
    CHECK(skeleton.points[1].radius == 0.0f);
    CHECK(NearlyEqual(skeleton.points[0].radius, 0.33f, 1.0e-6f));
    CHECK(skeleton.growth[0].status.isAxillary && !skeleton.growth[0].status.isApicalMeristem);
    CHECK(skeleton.growth[1].status.isApicalMeristem && skeleton.growth[1].status.isDormant);
    CHECK(skeleton.growth[0].development.budAge == 1);
    CHECK(skeleton.growth[1].development.budAge == 0);
    CHECK(NearlyEqual(skeleton.growth[0].meristem.daVinci, 0.66f, 1.0e-6f));
    CHECK(NearlyEqual(skeleton.growth[0].hormones.ethylene, 0.15f, 1.0e-6f));
    // 트인 하늘이다.
    CHECK(NearlyEqual(skeleton.growth[0].light.available, 0.5f, 0.05f));
    CHECK(skeleton.growth[0].light.branch == skeleton.growth[0].light.available);
}

TEST(PlantGrowing_RadiusGrowsFromTheBase) {
    PlantSkeleton skeleton(TestAllocator());
    PlantSeed(skeleton);
    PlantGrowerSettings settings = PlainSettings();
    settings.growthCycles = 4;
    Grow(settings, skeleton);
    REQUIRE(skeleton.points.Size() == 5);
    for (usize at = 0; at < 5; ++at) {
        const auto years = static_cast<float>(4 - at);
        CHECK(NearlyEqual(skeleton.points[at].radius, 0.33f * years, 1.0e-5f));
        CHECK(NearlyEqual(skeleton.growth[at].meristem.daVinci, 0.33f * (years + 1.0f), 1.0e-5f));
        CHECK(skeleton.growth[at].development.budAge == static_cast<int32>(4 - at));
    }

    CHECK(skeleton.points[4].lengthFromRoot == 100.0f);
}

// 곁눈은 그 해에 난 끝눈이 아니라 지난해의 눈에서 난다.
TEST(PlantGrowing_SideBudsGrowBranches) {
    PlantSkeleton skeleton(TestAllocator());
    PlantSeed(skeleton);
    PlantGrowerSettings settings = PlainSettings();
    GrowAllSides(settings);
    settings.growth.maxGeneration = 2;
    settings.trunkPhyllotaxy.type = PlantPhyllotaxyType::Decussate;
    settings.trunkPhyllotaxy.axilAngle = 30.0f;
    settings.growthCycles = 2;
    Grow(settings, skeleton);
    // 줄기의 점 셋과 씨앗에서 난 가지 둘이다.
    REQUIRE(skeleton.points.Size() == 5);
    REQUIRE(skeleton.branches.Size() == 3);
    for (usize at = 1; at < 3; ++at) {
        const PlantBranch& branch = skeleton.branches[at];
        CHECK(branch.parentNumber == 1 && branch.generation == 2);
        REQUIRE(branch.pointCount == 2);
        const uint32 tip = skeleton.PointsOf(branch)[1];
        const Vec3 direction = skeleton.growth[tip].directions.apical;
        // 잎겨드랑이각이 0이면 줄기와 직각이고 90이면 나란하다.
        CHECK(NearlyEqual(direction.z, 0.5f, 1.0e-5f));
        CHECK(skeleton.growth[tip].development.generation == 2);
        // 둘이 굵기를 반씩 섞어 나눈다.
        CHECK(NearlyEqual(skeleton.growth[tip].meristem.multiplier, 0.75f, 1.0e-6f));
        CHECK(NearlyEqual(skeleton.growth[tip].meristem.parentDot, 0.5f, 1.0e-5f));
    }

    const Vec3 first = skeleton.points[skeleton.PointsOf(skeleton.branches[1])[1]].position;
    const Vec3 second = skeleton.points[skeleton.PointsOf(skeleton.branches[2])[1]].position;
    CHECK(NearlyEqual(first + second, Vec3(0.0f, 0.0f, 25.0f), 1.0e-3f));
    // 한 눈에서 난 가지의 다빈치 값을 모두 더한다: 줄기 셋(0.33)과 가지 둘(0.2475)이다.
    CHECK(NearlyEqual(skeleton.growth[0].meristem.daVinci, 0.99f + 0.495f, 1.0e-5f));
    CHECK(skeleton.growth[0].status.numTriggered == 2 && skeleton.growth[0].status.isTriggered);
}

TEST(PlantGrowing_TipsSplitByTheSplitAngle) {
    PlantSkeleton skeleton(TestAllocator());
    PlantSeed(skeleton);
    PlantGrowerSettings settings = PlainSettings();
    settings.trunkBifurcation.isEnabled = true;
    settings.trunkBifurcation.splitChance = 1.0f;
    settings.trunkBifurcation.cytokininBuildup = 1.0f;
    settings.trunkBifurcation.cytokininRandomness = 0.0f;
    settings.growthCycles = 2;
    Grow(settings, skeleton);
    // 첫해의 끝은 바로 갈라질 수 있다. 첫 싹은 줄기를 잇는다.
    REQUIRE(skeleton.points.Size() == 4);
    REQUIRE(skeleton.branches.Size() == 2);
    CHECK(skeleton.branches[0].pointCount == 3);
    CHECK(skeleton.growth[1].status.isCodominant);
    const Vec3 a = skeleton.growth[2].directions.apical;
    const Vec3 b = skeleton.growth[3].directions.apical;
    // 둘 사이는 2 × (90 − 60)도다.
    CHECK(NearlyEqual(Dot(a, b), 0.5f, 1.0e-5f));
    CHECK(NearlyEqual(a.z, math::Cos(math::DegreesToRadians(30.0f)), 1.0e-5f));
    // 갈라진 싹의 세대는 그대로고 가지의 세대는 하나 높다.
    CHECK(skeleton.growth[3].development.generation == 1);
    CHECK(skeleton.branches[1].generation == 2);
}

TEST(PlantGrowing_EverySettingMatters) {
    const SettingChange changes[] = {
        {"growthCycles", [](PlantGrowerSettings& s) noexcept { s.growthCycles = 13; }},
        {"randomSeed", [](PlantGrowerSettings& s) noexcept { s.randomSeed = 7024; }},
        {"maxGeneration", [](PlantGrowerSettings& s) noexcept { s.growth.maxGeneration = 2; }},
        {"yearlyRadius", [](PlantGrowerSettings& s) noexcept { s.growth.yearlyRadius = 0.4f; }},
        {"plantLength", [](PlantGrowerSettings& s) noexcept { s.growth.plantLength = 500.0f; }},
        {"branchLength", [](PlantGrowerSettings& s) noexcept { s.growth.branchLength = 100.0f; },
         [](PlantGrowerSettings& s) noexcept { s.growth.apicalBasis = PlantRampBasis::Branch; }},
        {"segmentLength", [](PlantGrowerSettings& s) noexcept { s.growth.segmentLength = 20.0f; }},
        {"branchScale", [](PlantGrowerSettings& s) noexcept { s.growth.branchScale = 0.8f; }},
        {"lengthLightImpact",
         [](PlantGrowerSettings& s) noexcept { s.growth.lengthLightImpact = 0.5f; }},
        {"lengthRandomness",
         [](PlantGrowerSettings& s) noexcept { s.growth.lengthRandomness = 0.5f; }},
        {"lengthBias", [](PlantGrowerSettings& s) noexcept { s.growth.lengthBias = 0.5f; },
         [](PlantGrowerSettings& s) noexcept { s.growth.branchScale = 0.8f; }},
        {"whorlRadiusImpact",
         [](PlantGrowerSettings& s) noexcept { s.growth.whorlRadiusImpact = 1.0f; }},
        {"corymb", [](PlantGrowerSettings& s) noexcept { s.growth.corymb = 1.0f; }},
        {"apicalTrunkGrowth",
         [](PlantGrowerSettings& s) noexcept { s.growth.apicalTrunkGrowth = 0.5f; }},
        {"apicalBranchGrowth",
         [](PlantGrowerSettings& s) noexcept { s.growth.apicalBranchGrowth = 0.5f; }},
        {"apicalGradient",
         [](PlantGrowerSettings& s) noexcept { SetFlat(s.growth.apicalGradient, 0.5f); }},
        {"apicalBasis",
         [](PlantGrowerSettings& s) noexcept { s.growth.apicalBasis = PlantRampBasis::Branch; }},
        {"apicalBranchGradient",
         [](PlantGrowerSettings& s) noexcept {
             s.growth.useApicalBranchGradient = true;
             SetFlat(s.growth.apicalBranchGradient, 0.3f);
         }},
        {"apicalBranchBasis",
         [](PlantGrowerSettings& s) noexcept {
             s.growth.apicalBranchBasis = PlantRampBasis::Branch;
         },
         [](PlantGrowerSettings& s) noexcept { s.growth.useApicalBranchGradient = true; }},
        {"isAxillaryRetried",
         [](PlantGrowerSettings& s) noexcept { s.growth.isAxillaryRetried = false; }},
        {"axillaryTrunkGrowth",
         [](PlantGrowerSettings& s) noexcept { s.growth.axillaryTrunkGrowth = 0.8f; }},
        {"axillaryBranchGrowth",
         [](PlantGrowerSettings& s) noexcept { s.growth.axillaryBranchGrowth = 0.8f; }},
        {"axillaryGradient",
         [](PlantGrowerSettings& s) noexcept { SetFlat(s.growth.axillaryGradient, 0.5f); }},
        {"axillaryBasis",
         [](PlantGrowerSettings& s) noexcept { s.growth.axillaryBasis = PlantRampBasis::Branch; },
         [](PlantGrowerSettings& s) noexcept { s.growth.branchLength = 40.0f; }},
        {"axillaryBranchGradient",
         [](PlantGrowerSettings& s) noexcept {
             s.growth.useAxillaryBranchGradient = true;
             SetFlat(s.growth.axillaryBranchGradient, 0.7f);
         }},
        {"axillaryBranchBasis",
         [](PlantGrowerSettings& s) noexcept {
             s.growth.axillaryBranchBasis = PlantRampBasis::Branch;
         },
         [](PlantGrowerSettings& s) noexcept {
             s.growth.useAxillaryBranchGradient = true;
             s.growth.branchLength = 40.0f;
         }},
        {"trunk axilAngle",
         [](PlantGrowerSettings& s) noexcept { s.trunkPhyllotaxy.axilAngle = 50.0f; }},
        {"trunk type",
         [](PlantGrowerSettings& s) noexcept {
             s.trunkPhyllotaxy.type = PlantPhyllotaxyType::Opposite;
         }},
        {"trunk form",
         [](PlantGrowerSettings& s) noexcept {
             s.trunkPhyllotaxy.form = PlantSpiralForm::Tristichous;
         }},
        {"trunk additionalAngle",
         [](PlantGrowerSettings& s) noexcept { s.trunkPhyllotaxy.additionalAngle = 0.0f; }},
        {"trunk offset", [](PlantGrowerSettings& s) noexcept { s.trunkPhyllotaxy.offset = 20.0f; }},
        {"trunk flatten",
         [](PlantGrowerSettings& s) noexcept { s.trunkPhyllotaxy.flatten = 0.5f; }},
        {"trunk stagger",
         [](PlantGrowerSettings& s) noexcept { s.trunkPhyllotaxy.stagger = 0.3f; }},
        {"branch phyllotaxy same",
         [](PlantGrowerSettings& s) noexcept { s.isBranchPhyllotaxySame = true; }},
        {"branch axilAngle",
         [](PlantGrowerSettings& s) noexcept { s.branchPhyllotaxy.axilAngle = 50.0f; }},
        {"branch type",
         [](PlantGrowerSettings& s) noexcept {
             s.branchPhyllotaxy.type = PlantPhyllotaxyType::Opposite;
         }},
        {"branch additionalAngle",
         [](PlantGrowerSettings& s) noexcept { s.branchPhyllotaxy.additionalAngle = 15.0f; }},
        {"branch flatten",
         [](PlantGrowerSettings& s) noexcept { s.branchPhyllotaxy.flatten = 0.5f; }},
        {"branch stagger",
         [](PlantGrowerSettings& s) noexcept { s.branchPhyllotaxy.stagger = 0.3f; }},
        {"branch buds", [](PlantGrowerSettings& s) noexcept { s.branchPhyllotaxy.minBuds = 2; }},
        {"branch maxBuds", [](PlantGrowerSettings& s) noexcept { s.branchPhyllotaxy.maxBuds = 4; }},
        {"branch offset",
         [](PlantGrowerSettings& s) noexcept { s.branchPhyllotaxy.offset = 20.0f; }},
        {"branch isReset",
         [](PlantGrowerSettings& s) noexcept { s.branchPhyllotaxy.isReset = true; }},
        {"leaf same", [](PlantGrowerSettings& s) noexcept { s.isLeafPhyllotaxySame = true; }},
        {"leaf axilAngle",
         [](PlantGrowerSettings& s) noexcept { s.leafPhyllotaxy.axilAngle = 80.0f; }},
        {"leaf offset", [](PlantGrowerSettings& s) noexcept { s.leafPhyllotaxy.offset = 40.0f; }},
        {"leaf flatten", [](PlantGrowerSettings& s) noexcept { s.leafPhyllotaxy.flatten = 1.0f; }},
        {"leaf isReset", [](PlantGrowerSettings& s) noexcept { s.leafPhyllotaxy.isReset = true; }},
        {"leaf buds", [](PlantGrowerSettings& s) noexcept { s.leafPhyllotaxy.minBuds = 3; }},
        {"trunk splits",
         [](PlantGrowerSettings& s) noexcept { s.trunkBifurcation.isEnabled = false; }},
        {"branch splits",
         [](PlantGrowerSettings& s) noexcept { s.branchBifurcation.isEnabled = false; }},
        {"splitAngle",
         [](PlantGrowerSettings& s) noexcept { s.trunkBifurcation.splitAngle = 70.0f; }},
        {"splitBias", [](PlantGrowerSettings& s) noexcept { s.trunkBifurcation.splitBias = 0.3f; }},
        {"minSplits", [](PlantGrowerSettings& s) noexcept { s.branchBifurcation.minSplits = 3; }},
        {"maxSplits", [](PlantGrowerSettings& s) noexcept { s.branchBifurcation.maxSplits = 5; }},
        {"splitChance",
         [](PlantGrowerSettings& s) noexcept { s.branchBifurcation.splitChance = 0.1f; }},
        {"cytokininBuildup",
         [](PlantGrowerSettings& s) noexcept { s.branchBifurcation.cytokininBuildup = 0.2f; }},
        {"cytokininRandomness",
         [](PlantGrowerSettings& s) noexcept { s.branchBifurcation.cytokininRandomness = 1.0f; }},
        {"trunk falloff", [](PlantGrowerSettings& s) noexcept { s.trunkAuxin.falloff = 0.0f; }},
        {"trunk dominance",
         [](PlantGrowerSettings& s) noexcept { s.trunkAuxin.apicalDominance = 0.6f; }},
        {"trunk radicalAuxin",
         [](PlantGrowerSettings& s) noexcept { s.trunkAuxin.radicalAuxin = 1.0f; }},
        {"branch falloff", [](PlantGrowerSettings& s) noexcept { s.branchAuxin.falloff = 0.0f; }},
        {"branch dominance",
         [](PlantGrowerSettings& s) noexcept { s.branchAuxin.apicalDominance = 0.6f; }},
        {"branch radicalAuxin",
         [](PlantGrowerSettings& s) noexcept { s.branchAuxin.radicalAuxin = 1.0f; }},
        {"trunk apical light",
         [](PlantGrowerSettings& s) noexcept { s.trunkPhototropism.apical = 0.5f; }},
        {"trunk apicalBias",
         [](PlantGrowerSettings& s) noexcept { s.trunkPhototropism.apicalBias = 0.9f; }},
        {"trunk axillary light",
         [](PlantGrowerSettings& s) noexcept { s.trunkPhototropism.axillary = 0.5f; }},
        {"trunk axillaryBias",
         [](PlantGrowerSettings& s) noexcept { s.trunkPhototropism.axillaryBias = 0.1f; }},
        {"lightRequirement",
         [](PlantGrowerSettings& s) noexcept { s.branchPhototropism.lightRequirement = 0.55f; }},
        {"branch apical light",
         [](PlantGrowerSettings& s) noexcept { s.branchPhototropism.apical = 0.5f; }},
        {"branch apicalBias",
         [](PlantGrowerSettings& s) noexcept { s.branchPhototropism.apicalBias = 0.9f; }},
        {"branch axillary light",
         [](PlantGrowerSettings& s) noexcept { s.branchPhototropism.axillary = 0.5f; }},
        {"branch axillaryBias",
         [](PlantGrowerSettings& s) noexcept { s.branchPhototropism.axillaryBias = 0.1f; }},
        {"trunk apicalRandomAngle",
         [](PlantGrowerSettings& s) noexcept { s.trunkDirectional.apicalRandomAngle = 9.0f; }},
        {"trunk axillaryRandomAngle",
         [](PlantGrowerSettings& s) noexcept { s.trunkDirectional.axillaryRandomAngle = 9.0f; }},
        {"trunk splitRandomAngle",
         [](PlantGrowerSettings& s) noexcept { s.trunkDirectional.splitRandomAngle = 9.0f; }},
        {"branch apicalRandomAngle",
         [](PlantGrowerSettings& s) noexcept { s.branchDirectional.apicalRandomAngle = 9.0f; }},
        {"branch axillaryRandomAngle",
         [](PlantGrowerSettings& s) noexcept { s.branchDirectional.axillaryRandomAngle = 9.0f; }},
        {"branch splitRandomAngle",
         [](PlantGrowerSettings& s) noexcept { s.branchDirectional.splitRandomAngle = 9.0f; },
         [](PlantGrowerSettings& s) noexcept {
             s.branchBifurcation.splitChance = 1.0f;
             s.branchBifurcation.cytokininBuildup = 1.0f;
             s.gravity.breakThreshold = 1.0f;
         }},
        {"force", [](PlantGrowerSettings& s) noexcept { s.gravity.force = 5.0f; }},
        {"cellWeight", [](PlantGrowerSettings& s) noexcept { s.gravity.cellWeight = 5.0f; }},
        {"foliageWeight", [](PlantGrowerSettings& s) noexcept { s.gravity.foliageWeight = 0.1f; }},
        {"breakThreshold",
         [](PlantGrowerSettings& s) noexcept { s.gravity.breakThreshold = 0.02f; }},
        {"groundContact",
         [](PlantGrowerSettings& s) noexcept { s.gravity.groundContact = PlantGroundContact::Lie; },
         [](PlantGrowerSettings& s) noexcept { s.gravity.foliageWeight = 0.5f; }},
        {"minUpwardness", [](PlantGrowerSettings& s) noexcept { s.gravity.minUpwardness = 0.6f; }},
        {"trunkReinforcement",
         [](PlantGrowerSettings& s) noexcept { s.gravity.trunkReinforcement = 0.0f; }},
        {"youngStiffness",
         [](PlantGrowerSettings& s) noexcept { s.gravity.youngStiffness = 1000.0f; }},
        {"matureStiffness",
         [](PlantGrowerSettings& s) noexcept { s.gravity.matureStiffness = 1000.0f; }},
        {"stiffeningYears",
         [](PlantGrowerSettings& s) noexcept { s.gravity.stiffeningYears = 50.0f; }},
        {"startScale", [](PlantGrowerSettings& s) noexcept { s.foliage.startScale = 5.0f; }},
        {"endScale", [](PlantGrowerSettings& s) noexcept { s.foliage.endScale = 6.0f; }},
        {"developmentTime",
         [](PlantGrowerSettings& s) noexcept { s.foliage.developmentTime = 0.02f; }},
        {"density", [](PlantGrowerSettings& s) noexcept { s.foliage.density = 3; }},
        {"ethyleneBuildup",
         [](PlantGrowerSettings& s) noexcept { s.foliage.ethyleneBuildup = 0.3f; }},
        {"ethyleneThreshold",
         [](PlantGrowerSettings& s) noexcept { s.foliage.ethyleneThreshold = 0.2f; }},
        {"abscisicAcid", [](PlantGrowerSettings& s) noexcept { s.foliage.abscisicAcid = 0.5f; }},
        {"auxinRetention",
         [](PlantGrowerSettings& s) noexcept { s.foliage.auxinRetention = 1.0f; }},
        {"isSenescent", [](PlantGrowerSettings& s) noexcept { s.isSenescent = false; }},
        {"age", [](PlantGrowerSettings& s) noexcept { s.ageSenescence.age = 6; }},
        {"degradation",
         [](PlantGrowerSettings& s) noexcept { s.ageSenescence.degradation = 0.1f; }},
        {"age mode",
         [](PlantGrowerSettings& s) noexcept { s.ageSenescence.mode = PlantAgingMode::Fall; }},
        {"age retention",
         [](PlantGrowerSettings& s) noexcept { s.ageSenescence.retention = 1.0f; }},
        {"age minYears", [](PlantGrowerSettings& s) noexcept { s.ageSenescence.minYears = 3; },
         [](PlantGrowerSettings& s) noexcept { s.ageSenescence.mode = PlantAgingMode::Fall; }},
        {"age maxYears", [](PlantGrowerSettings& s) noexcept { s.ageSenescence.maxYears = 1; },
         [](PlantGrowerSettings& s) noexcept { s.ageSenescence.mode = PlantAgingMode::Fall; }},
        {"light threshold",
         [](PlantGrowerSettings& s) noexcept { s.lightSenescence.threshold = 0.3f; }},
        {"light minYears", [](PlantGrowerSettings& s) noexcept { s.lightSenescence.minYears = 3; }},
        {"light maxYears", [](PlantGrowerSettings& s) noexcept { s.lightSenescence.maxYears = 9; }},
        {"light retention",
         [](PlantGrowerSettings& s) noexcept { s.lightSenescence.retention = 1.0f; }},
    };
    // 하나가 모두를 보일 수는 없다. 둘째 식물은 갈라지지 않아 곁가지가 많고 일찍 늙는다.
    PlantGrowerSettings split(TestAllocator());
    UseEverything(split);
    PlantGrowerSettings old(TestAllocator());
    UseEverything(old);
    old.trunkBifurcation.isEnabled = false;
    old.branchBifurcation.isEnabled = false;
    old.ageSenescence.age = 5;
    old.ageSenescence.retention = 0.85f;
    const PlantGrowerSettings* const bases[] = {&split, &old};
    PlantSkeleton splitPlant(TestAllocator());
    PlantSkeleton oldPlant(TestAllocator());
    PlantSkeleton* const expected[] = {&splitPlant, &oldPlant};
    for (usize at = 0; at < 2; ++at) {
        PlantSeed(*expected[at]);
        Grow(*bases[at], *expected[at]);
    }

    for (const SettingChange& change : changes) {
        bool isUsed = false;
        for (usize at = 0; at < 2 && !isUsed; ++at) {
            PlantGrowerSettings settings(TestAllocator());
            REQUIRE(settings.TryCopyFrom(*bases[at]));
            PlantSkeleton plain(TestAllocator());
            if (change.base != nullptr) {
                change.base(settings);
                PlantSeed(plain);
                Grow(settings, plain);
            }

            change.change(settings);
            PlantSkeleton skeleton(TestAllocator());
            PlantSeed(skeleton);
            Grow(settings, skeleton);
            isUsed = !IsSamePlant(skeleton, change.base != nullptr ? plain : *expected[at]);
        }

        if (!isUsed) {
            std::printf("  no effect: %s\n", change.name);
            CHECK(false);
        }
    }
}

// 씨앗 하나로는 드러나지 않는 둘이다: 씨앗들의 굵기의 비와, 앞 성장에서 온 눈의 보강이다.
TEST(PlantGrowing_SeedRadiusAndResumedBudsMatter) {
    PlantSeeds seeds(TestAllocator());
    for (const float radius : {1.0f, 2.0f}) {
        PlantSeedPoint seed;
        seed.position = Vec3(radius * 1.0e5f, 0.0f, 0.0f);
        seed.radius = radius;
        REQUIRE(seeds.points.TryPushBack(seed));
    }

    PlantGrowerSettings settings = PlainSettings();
    settings.growth.seedRadiusEffect = 1.0f;
    PlantSkeleton pair(TestAllocator());
    REQUIRE(PlantSeedStems({}, seeds, pair));
    Grow(settings, pair);
    REQUIRE(pair.branches.Size() == 2);
    const float thin = pair.points[pair.PointsOf(pair.branches[0])[1]].lengthFromRoot;
    const float thick = pair.points[pair.PointsOf(pair.branches[1])[1]].lengthFromRoot;
    CHECK(NearlyEqual(thick, thin * 2.0f, 1.0e-4f));

    PlantSkeleton young(TestAllocator());
    PlantSeed(young);
    PlantGrowerSettings heavy(TestAllocator());
    UseEverything(heavy);
    heavy.growthCycles = 8;
    Grow(heavy, young);
    PlantSkeleton strong(TestAllocator());
    REQUIRE(strong.CopyFrom(young));
    heavy.growthCycles = 3;
    heavy.gravity.inputReinforcement = 0.0f;
    Grow(heavy, young);
    heavy.gravity.inputReinforcement = 1.0f;
    Grow(heavy, strong);
    CHECK(!IsSamePlant(young, strong));
}

// 무게가 없으면 문턱이 0이어도 부러지지 않는다.
TEST(PlantGrowing_StraightBranchesNeverBreak) {
    PlantGrowerSettings settings = PlainSettings();
    GrowAllSides(settings);
    settings.growth.maxGeneration = 3;
    settings.growthCycles = 10;
    settings.gravity.breakThreshold = 1.0f;
    PlantSkeleton strong(TestAllocator());
    PlantSeed(strong);
    Grow(settings, strong);
    settings.gravity.breakThreshold = 0.0f;
    PlantSkeleton brittle(TestAllocator());
    PlantSeed(brittle);
    Grow(settings, brittle);
    CHECK(strong.points.Size() > 100);
    CHECK(IsSamePlant(strong, brittle));
}

// 5년과 5년을 이은 것은 10년과 비트까지 같다.
TEST(PlantGrowing_ContinuingEqualsGrowingAtOnce) {
    for (const bool isFull : {false, true}) {
        for (const int32 firstYears : {1, 5, 9}) {
            PlantGrowerSettings settings(TestAllocator());
            if (isFull) {
                UseEverything(settings);
            }

            settings.ageSenescence.resetOnResume = false;
            settings.gravity.inputReinforcement = 0.0f;
            settings.growthCycles = 14;
            PlantSkeleton whole(TestAllocator());
            PlantSeed(whole);
            Grow(settings, whole);

            PlantSkeleton parts(TestAllocator());
            PlantSeed(parts);
            settings.growthCycles = firstYears;
            Grow(settings, parts);
            settings.growthCycles = 14 - firstYears;
            Grow(settings, parts);
            CHECK(whole.points.Size() > 20);
            CHECK(IsSamePlant(parts, whole));
        }
    }
}

TEST(PlantGrowing_ResumingCountsBranchYearsAgain) {
    PlantGrowerSettings settings = PlainSettings();
    GrowAllSides(settings);
    settings.growthCycles = 4;
    PlantSkeleton skeleton(TestAllocator());
    PlantSeed(skeleton);
    Grow(settings, skeleton);
    PlantSkeleton kept(TestAllocator());
    REQUIRE(kept.CopyFrom(skeleton));
    settings.growthCycles = 1;
    Grow(settings, skeleton);
    CHECK(skeleton.growth[0].development.branchAge == 1);
    // 눈의 나이와 식물의 나이는 이어진다.
    CHECK(skeleton.growth[0].development.budAge == 5);
    CHECK(skeleton.branches[0].plantAge == 5);
    settings.ageSenescence.resetOnResume = false;
    Grow(settings, kept);
    CHECK(kept.growth[0].development.branchAge == 5);
}

// 멀리 씨앗을 더 심어도 첫 식물은 그대로다.
TEST(PlantGrowing_AnotherSeedLeavesTheFirstPlant) {
    PlantGrowerSettings settings(TestAllocator());
    UseEverything(settings);
    PlantSkeleton alone(TestAllocator());
    PlantSeed(alone);
    Grow(settings, alone);
    const Vec3 places[] = {Vec3(), Vec3(1.0e6f, 0.0f, 0.0f)};
    PlantSkeleton both(TestAllocator());
    PlantSeedsAt(both, places);
    // 씨앗이 둘이면 서로 벌어지는 쪽으로 기울므로 첫 씨앗을 되돌린다.
    both.growth[0] = alone.growth[0];
    PlantSkeleton seed(TestAllocator());
    PlantSeed(seed);
    both.growth[0] = seed.growth[0];
    Grow(settings, both);
    usize found = 0;
    for (usize at = 0; at < alone.points.Size(); ++at) {
        for (usize other = 0; other < both.points.Size(); ++other) {
            if (alone.growth[at].key == both.growth[other].key) {
                ++found;
                CHECK(alone.points[at].position == both.points[other].position);
                CHECK(alone.growth[at] == both.growth[other]);
            }
        }
    }

    CHECK(found == alone.points.Size());
}

TEST(PlantGrowing_ThreadsDoNotChangeThePlant) {
    PlantGrowerSettings settings(TestAllocator());
    UseEverything(settings);
    PlantSkeleton alone(TestAllocator());
    PlantSeed(alone);
    Grow(settings, alone);
    WorkerScheduler scheduler(TestAllocator());
    WorkerSchedulerConfig config;
    config.workerCount = 3;
    REQUIRE(scheduler.Start(config));
    PlantSkeleton shared(TestAllocator());
    PlantSeed(shared);
    PlantGrowthInputs inputs;
    inputs.scheduler = &scheduler;
    REQUIRE(GrowPlants(settings, inputs, shared));
    CHECK(IsSamePlant(alone, shared));
}

// 기본값으로 오래 키워도 규칙을 지키고, 갑자기 무너지지 않는다.
TEST(PlantGrowing_DefaultTreeLivesForDecades) {
    PlantSkeleton skeleton(TestAllocator());
    PlantSeed(skeleton);
    PlantGrowerSettings settings(TestAllocator());
    settings.growthCycles = 2;
    settings.ageSenescence.resetOnResume = false;
    // 이어 키운 눈을 튼튼하게 하지 않아야 한 번에 키운 것과 같다.
    settings.gravity.inputReinforcement = 0.0f;
    usize most = 0;
    for (int32 year = 2; year <= 22; year += 2) {
        Grow(settings, skeleton);
        CHECK(skeleton.points.Size() * 3 > most * 2);
        most = math::Max(most, skeleton.points.Size());
    }

    CHECK(most > 150 && most < 5000);
}

TEST(PlantGrowing_BadInputsAreRefused) {
    PlantSkeleton empty(TestAllocator());
    PlantGrowerSettings settings(TestAllocator());
    CHECK(GrowPlants(settings, {}, empty));
    CHECK(empty.points.IsEmpty());

    PlantSkeleton skeleton(TestAllocator());
    PlantSeed(skeleton);
    PlantSkeleton before(TestAllocator());
    REQUIRE(before.CopyFrom(skeleton));
    settings.growthCycles = 0;
    CHECK(GrowPlants(settings, {}, skeleton).Error() == ErrorCode::InvalidArgument);
    settings.growthCycles = 1;
    const PlantObstacle missing[] = {PlantObstacle{}};
    PlantGrowthInputs inputs;
    inputs.obstacles = missing;
    CHECK(GrowPlants(settings, inputs, skeleton).Error() == ErrorCode::InvalidArgument);
    auto cancel = CancelSource::Create(TestAllocator());
    REQUIRE(cancel);
    cancel.Value().Cancel();
    CHECK(GrowPlants(settings, {}, skeleton, cancel.Value().Token()).Error() ==
          ErrorCode::Cancelled);
    CHECK(IsSamePlant(before, skeleton));

    // 성장 자료가 없는 뼈대다.
    PlantSkeleton bare(TestAllocator());
    plant_skeleton::BuildSmallPlant(bare);
    CHECK(GrowPlants(settings, {}, bare).Error() == ErrorCode::InvalidArgument);
}

} // namespace rocks::test::plant_growing
