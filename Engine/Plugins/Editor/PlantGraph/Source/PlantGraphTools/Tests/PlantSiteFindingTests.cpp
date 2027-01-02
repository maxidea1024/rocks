// 가지에서 놓을 자리를 찾는 시험이다(Docs/Design/Foliage 17.13절, 17.16절).
#include "PlantSiteTestSupport.h"

#include <Base/InitializerList.h>

namespace rocks::test::plant_site_finding {

namespace {

using namespace plant_site;

// 점들을 잇는 줄기 하나다. 성장 자료가 없다.
void BuildLine(SitePlant& plant, Span<const Vec3> places) noexcept {
    Array<uint32> points(TestAllocator());
    for (const Vec3& place : places) {
        CHECK(points.TryPushBack(AddPoint(plant.skeleton, place, 1.0f)));
    }

    AddBranch(plant.skeleton, 1, 0, 1, 1, points.View());
    plant.Finish();
}

} // namespace

// 곧은 줄기에 넷이 고르게 놓이고 번갈아 반대쪽을 본다. 밑동의 자리는 비지만 차례에는 든다.
TEST(PlantSites_ParametricPlacesByHand) {
    SitePlant plant;
    BuildGrownPole(plant);
    const auto settings = ParametricSites(5, PlantDistributionBasis::Branch);
    const Array<PlantSite> sites = plant.Find(settings);
    REQUIRE(sites.Size() == 4);
    for (usize at = 0; at < 4; ++at) {
        const PlantSite& site = sites[at];
        const float height = 100.0f * static_cast<float>(at + 1);
        CHECK(IsNearTo(site.position, Vec3(0.0f, 0.0f, height)));
        CHECK(IsNearTo(site.lengthFromRoot, height));
        CHECK(IsNearTo(site.scale, 1.0f - 0.9f * height / 400.0f, 1.0e-5f));
    }

    CHECK(IsNearTo(sites[0].aim, Vec3(-1.0f, 0.0f, 0.0f)));
    CHECK(IsNearTo(sites[1].aim, Vec3(1.0f, 0.0f, 0.0f)));
    CHECK(IsNearTo(sites[0].face, Vec3(0.0f, 0.0f, 1.0f)));
    // 꼭 점 위면 그 점이고, 끝만 앞 마디의 끝이다.
    CHECK(sites[0].segment == 1 && sites[0].fraction == 0.0f);
    CHECK(sites[3].segment == 3 && sites[3].fraction == 1.0f);
    // 끝의 것은 가지를 따라 뻗고 가지의 위쪽을 본다.
    CHECK(IsNearTo(sites[3].aim, Vec3(0.0f, 0.0f, 1.0f)));
    CHECK(IsNearTo(sites[3].face, Vec3(0.0f, 1.0f, 0.0f)));
}

// 자리의 수는 가지의 길이를 따르고, Plant면 밑동에서 가까운 가지가 더 많이 가진다.
TEST(PlantSites_ParametricBases) {
    SitePlant plant;
    BuildSmallPlant(plant.skeleton);
    plant.Finish();
    const auto onPlant = plant.Find(ParametricSites(10, PlantDistributionBasis::Plant));
    // 평균 125와 가장 긴 300 사이의 182.75다. 여섯 자리이고 줄기는 밑동을 비운다.
    CHECK(SitesOnBranch(onPlant, 0) == 5 && SitesOnBranch(onPlant, 1) == 4);
    for (usize at = 0, seen = 0; at < onPlant.Size(); ++at) {
        if (onPlant[at].branch == 1) {
            const float length = 10.0f + 30.0f * static_cast<float>(seen++);
            CHECK(IsNearTo(onPlant[at].lengthFromRoot, 100.0f + length));
        }
    }

    const auto onBranch = plant.Find(ParametricSites(10, PlantDistributionBasis::Branch));
    CHECK(SitesOnBranch(onBranch, 0) == 9 && SitesOnBranch(onBranch, 1) == 2);
    // 자리가 하나인 짧은 가지는 끝에 놓는다.
    CHECK(SitesOnBranch(onBranch, 2) == 1 && SitesOnBranch(onBranch, 3) == 1);
    for (const PlantSite& site : onBranch) {
        if (site.branch == 2) {
            CHECK(IsNearTo(site.position, Vec3(0.0f, 50.0f, 200.0f)));
        }
    }

    CHECK(plant.Find(ParametricSites(0, PlantDistributionBasis::Branch)).IsEmpty());
    CHECK(plant.Find(ParametricSites(1, PlantDistributionBasis::Plant)).Size() == 4);
}

TEST(PlantSites_ParametricRangeCurveAndGenerations) {
    SitePlant plant;
    BuildSmallPlant(plant.skeleton);
    plant.Finish();
    auto settings = ParametricSites(4, PlantDistributionBasis::Branch);
    settings.parametric.lastGeneration = 1;
    settings.parametric.range = Interval<float>(0.25f, 0.75f);
    const auto within = plant.Find(settings);
    REQUIRE(within.Size() == 4);
    CHECK(IsNearTo(within[0].position.z, 75.0f) && IsNearTo(within[3].position.z, 225.0f));
    // 크기의 곡선은 range 안에서 0–1이다.
    CHECK(IsNearTo(within[0].scale, 1.0f, 1.0e-5f) && IsNearTo(within[3].scale, 0.1f, 1.0e-5f));

    // 폭이 없는 range는 한 자리다.
    settings.parametric.range = Interval<float>(0.5f, 0.5f);
    const auto single = plant.Find(settings);
    REQUIRE(single.Size() == 1);
    CHECK(IsNearTo(single[0].position.z, 150.0f));

    // 곡선이 0–1을 벗어나도 가지를 벗어나지 않는다.
    settings.parametric.range = Interval<float>(0.0f, 1.0f);
    MakeFlat(settings.parametric.spacingCurve, 7.0f);
    const auto clamped = plant.Find(settings);
    REQUIRE(clamped.Size() == 1);
    CHECK(IsNearTo(clamped[0].position.z, 300.0f));

    settings.parametric.firstGeneration = 3;
    settings.parametric.lastGeneration = 3;
    const auto twigs = plant.Find(settings);
    REQUIRE(!twigs.IsEmpty());
    CHECK(SitesOnBranch(twigs, 3) == twigs.Size());
}

TEST(PlantSites_ParametricAngleAndScale) {
    SitePlant plant;
    BuildGrownPole(plant);
    auto settings = ParametricSites(5, PlantDistributionBasis::Branch);
    MakeFlat(settings.parametric.axilAngleCurve, 1.0f);
    settings.parametric.axilAngle = 30.0f;
    auto sites = plant.Find(settings);
    REQUIRE(sites.Size() == 4);
    CHECK(IsNearTo(sites[1].aim, Vec3(0.8660254f, 0.0f, 0.5f)));
    CHECK(IsNearTo(sites[1].face, Vec3(-0.5f, 0.0f, 0.8660254f)));
    settings.parametric.axilAngle = 90.0f;
    // 더 기울여도 90도에서 멈춘다.
    settings.parametric.axilAngleRandom = Interval<float>(40.0f, 45.0f);
    sites = plant.Find(settings);
    CHECK(IsNearTo(sites[1].aim, Vec3(0.0f, 0.0f, 1.0f)));

    // 크기가 0이거나 음수면 놓지 않는다.
    MakeFlat(settings.parametric.scaleCurve, 0.0f);
    CHECK(plant.Find(settings).IsEmpty());
    MakeFlat(settings.parametric.scaleCurve, -1.0f);
    CHECK(plant.Find(settings).IsEmpty());

    SitePlant small;
    BuildSmallPlant(small.skeleton);
    small.Finish();
    auto shorter = ParametricSites(3, PlantDistributionBasis::Branch);
    shorter.parametric.scaleBasis = PlantDistributionBasis::Branch;
    shorter.parametric.branchScaleImpact = 1.0f;
    MakeFlat(shorter.parametric.scaleCurve, 1.0f);
    const auto shortened = small.Find(shorter);
    REQUIRE(!shortened.IsEmpty());
    for (const PlantSite& site : shortened) {
        const float length = site.branch == 0 ? 300.0f : site.branch == 1 ? 100.0f : 50.0f;
        CHECK(IsNearTo(site.scale, length / 300.0f, 1.0e-5f));
    }
}

// 점을 더 촘촘히 놓은 같은 줄기에는 같은 자리에 놓인다.
TEST(PlantSites_DoNotFollowTheMeshResolution) {
    SitePlant coarse;
    SitePlant fine;
    BuildGrownPole(coarse, 3);
    BuildGrownPole(fine, 41);
    for (const bool isHormone : {false, true}) {
        const auto settings =
            isHormone ? HormoneSites(30.0f) : ParametricSites(13, PlantDistributionBasis::Plant);
        const auto left = coarse.Find(settings);
        const auto right = fine.Find(settings);
        REQUIRE(left.Size() == right.Size() && !left.IsEmpty());
        for (usize at = 0; at < left.Size(); ++at) {
            CHECK(IsNearTo(left[at].position, right[at].position, 0.01f));
            CHECK(IsNearTo(left[at].aim, right[at].aim));
            CHECK(IsNearTo(left[at].scale, right[at].scale, 0.001f));
        }
    }
}

// 아주 짧은 가지, 부모의 끝에 붙은 가지, 길이가 0인 가지다.
TEST(PlantSites_OddBranches) {
    SitePlant plant;
    PlantSkeleton& skeleton = plant.skeleton;
    plant_body::BuildPole(skeleton, 3);
    const uint32 tiny = AddPoint(skeleton, Vec3(0.05f, 0.0f, 100.0f));
    const uint32 onward = AddPoint(skeleton, Vec3(0.0f, 30.0f, 200.0f));
    const uint32 same = AddPoint(skeleton, Vec3(0.0f, 0.0f, 100.0f));
    AddBranch(skeleton, 2, 1, 1, 2, Span<const uint32>({1u, tiny}));
    AddBranch(skeleton, 3, 1, 1, 2, Span<const uint32>({2u, onward}));
    AddBranch(skeleton, 4, 1, 1, 2, Span<const uint32>({1u, same}));
    plant.Finish();
    for (const auto basis : {PlantDistributionBasis::Plant, PlantDistributionBasis::Branch}) {
        const auto sites = plant.Find(ParametricSites(200, basis));
        CHECK(SitesOnBranch(sites, 1) == 1 && SitesOnBranch(sites, 3) == 0);
        CHECK(SitesOnBranch(sites, 2) >= 1);
        for (const PlantSite& site : sites) {
            CHECK(site.position.IsFinite() && IsNearTo(site.aim.Length(), 1.0f) &&
                  IsNearTo(site.face.Length(), 1.0f));
            if (site.branch == 2 && basis == PlantDistributionBasis::Plant) {
                CHECK(IsNearTo(site.position, Vec3(0.0f, 30.0f, 200.0f)));
            }
        }
    }
}

// 호르몬은 끝에서부터 간격마다 놓고 문턱을 넘으면 비운다.
TEST(PlantSites_HormonePlacesByHand) {
    SitePlant plant;
    BuildGrownPole(plant);
    auto settings = HormoneSites(50.0f, 0.5f);
    auto sites = plant.Find(settings);
    REQUIRE(sites.Size() == 5);
    for (usize at = 0; at < 5; ++at) {
        const float height = 400.0f - 50.0f * static_cast<float>(at);
        CHECK(IsNearTo(sites[at].position.z, height));
        // 끝에서 0.5, 밑동에서 1이다.
        CHECK(IsNearTo(sites[at].scale, 0.5f + 0.5f * (1.0f - height / 400.0f), 1.0e-5f));
    }

    // 35도로 벌어지고 번갈아 놓인다. 끝의 것이 첫 자리다.
    CHECK(IsNearTo(sites[1].aim, Vec3(-0.5735764f, 0.0f, 0.8191520f)));
    CHECK(IsNearTo(sites[2].aim, Vec3(0.5735764f, 0.0f, 0.8191520f)));
    CHECK(IsNearTo(sites[1].face, Vec3(0.0f, 1.0f, 0.0f)));

    settings.hormone.maxPerBranch = 3;
    CHECK(plant.Find(settings).Size() == 3);
    settings.hormone.maxPerBranch = 0;
    CHECK(plant.Find(settings).IsEmpty());

    // 모두 놓아도 밑동은 비운다.
    CHECK(plant.Find(HormoneSites(50.0f)).Size() == 8);
}

TEST(PlantSites_HormoneCurves) {
    SitePlant plant;
    BuildGrownPole(plant);
    auto settings = HormoneSites(50.0f);
    settings.hormone.spacingCurveEffect = 0.1f;
    auto sites = plant.Find(settings);
    REQUIRE(sites.Size() > 2);
    CHECK(IsNearTo(sites[1].position.z, 300.0f) && IsNearTo(sites[2].position.z, 212.5f));
    // 음수인 곡선은 간격을 줄이지 않는다.
    settings.hormone.spacingCurveEffect = 1.0f;
    MakeFlat(settings.hormone.spacingCurve, -0.1f);
    CHECK(plant.Find(settings).Size() == 8);

    settings = HormoneSites(50.0f);
    settings.hormone.branchScaleImpact = 1.0f;
    sites = plant.Find(settings);
    REQUIRE(sites.Size() == 8);
    // 높이 350은 0.125 × 2.1이고, 200은 1을 넘어 잘린다.
    CHECK(IsNearTo(sites[1].scale, 0.5f + 0.5f * 0.2625f, 1.0e-5f));
    CHECK(IsNearTo(sites[4].scale, 1.0f, 1.0e-5f));

    for (const float angle : {0.0f, 90.0f}) {
        settings.hormone.axilAngle = angle;
        sites = plant.Find(settings);
        CHECK(IsNearTo(sites[2].aim,
                       angle == 0.0f ? Vec3(0.0f, 0.0f, 1.0f) : Vec3(1.0f, 0.0f, 0.0f)));
    }

    // 곡선만 쓰면 밑동에서 가장 벌어진다. 높이 200은 절반이다.
    settings.hormone.axilAngleCurveEffect = 1.0f;
    settings.hormone.axilAngleCurveMax = 60.0f;
    sites = plant.Find(settings);
    CHECK(IsNearTo(sites[4].aim, Vec3(0.5f, 0.0f, 0.8660254f)));
    settings.hormone.isAxilAngleSet = false;
    sites = plant.Find(settings);
    CHECK(IsNearTo(sites[4].aim, Vec3(1.0f, 0.0f, 0.0f)));
}

// 여럿이 나는 잎차례는 가지에 수직인 면에서 고르게 돈다. 휜 가지에서도 그렇다.
TEST(PlantSites_WhorlsStayAroundTheBranch) {
    SitePlant plant;
    Array<Vec3> places(TestAllocator());
    for (uint32 at = 0; at <= 32; ++at) {
        // 4분의 3바퀴를 도는 가지다.
        const float turn = math::Pi<float> * 1.5f * static_cast<float>(at) / 32.0f;
        REQUIRE(places.TryPushBack(
            Vec3(100.0f - 100.0f * math::Cos(turn), 0.0f, 100.0f * math::Sin(turn))));
    }

    BuildLine(plant, places.View());
    auto settings = ParametricSites(20, PlantDistributionBasis::Branch);
    settings.parametric.arrangement.type = PlantPhyllotaxyType::Whorled;
    settings.parametric.arrangement.minBuds = 3;
    // 처음부터 더 작은 값이면 minBuds로 본다.
    settings.parametric.arrangement.maxBuds = 1;
    settings.parametric.arrangement.additionalAngle = -90.0f;
    const auto sites = plant.Find(settings);
    REQUIRE(sites.Size() == 18 * 3 + 1);
    const PlantSite* before = nullptr;
    for (usize at = 0; at + 3 < sites.Size(); at += 3) {
        const PlantSite& first = sites[at];
        for (usize other = 1; other < 3; ++other) {
            CHECK(IsNearTo(Dot(first.aim, sites[at + other].aim), -0.5f, 0.001f));
        }

        // 기울기가 0이면 정면이 가지의 방향이다.
        CHECK(IsNearTo(Dot(first.aim, first.face), 0.0f, 0.001f));
        // 돌지 않으므로 이웃 자리의 첫 잎은 비슷한 쪽이다.
        CHECK(before == nullptr || Dot(before->aim, first.aim) > 0.9f);
        before = &first;
    }

    settings.parametric.arrangement.isTipSingle = false;
    CHECK(plant.Find(settings).Size() == 19 * 3);
    for (const auto type : {PlantPhyllotaxyType::Opposite, PlantPhyllotaxyType::Decussate}) {
        settings.parametric.arrangement.type = type;
        CHECK(plant.Find(settings).Size() == 19 * 2);
    }
}

// 여럿의 수는 범위 안에서 고르게 나온다.
TEST(PlantSites_WhorlCountsAreEven) {
    SitePlant plant;
    BuildGrownPole(plant);
    auto settings = ParametricSites(3001, PlantDistributionBasis::Branch);
    settings.parametric.arrangement.type = PlantPhyllotaxyType::Whorled;
    settings.parametric.arrangement.minBuds = 2;
    settings.parametric.arrangement.maxBuds = 4;
    const auto sites = plant.Find(settings);
    usize counts[5] = {};
    for (usize at = 0; at < sites.Size();) {
        usize end = at + 1;
        while (end < sites.Size() && sites[end].position == sites[at].position) {
            ++end;
        }

        if (end < sites.Size()) {
            REQUIRE(end - at >= 2 && end - at <= 4);
            ++counts[end - at];
        }

        at = end;
    }

    for (usize count = 2; count <= 4; ++count) {
        CHECK(counts[count] > 880 && counts[count] < 1120);
    }
}

TEST(PlantSites_StartFromTheUpDirectionWhenReset) {
    SitePlant plant;
    BuildGrownPole(plant);
    auto settings = ParametricSites(5, PlantDistributionBasis::Branch);
    settings.parametric.arrangement.additionalAngle = 180.0f;
    settings.parametric.arrangement.isReset = true;
    // apical × up = Z × Y = −X다.
    CHECK(IsNearTo(plant.Find(settings)[0].aim, Vec3(-1.0f, 0.0f, 0.0f)));
    settings.parametric.arrangement.offset = 90.0f;
    CHECK(IsNearTo(Dot(plant.Find(settings)[0].aim, Vec3(-1.0f, 0.0f, 0.0f)), 0.0f, 0.001f));
}

// 바깥으로 옮기면 껍질 위다. 끝의 것과 나란한 것은 옮기지 않는다.
TEST(PlantSites_TrunkOffsetMovesToTheBark) {
    SitePlant plant;
    BuildGrownPole(plant);
    auto settings = HormoneSites(50.0f);
    const auto sites = plant.Find(settings, 1.0f);
    REQUIRE(sites.Size() == 8);
    CHECK(IsNearTo(sites[0].position, Vec3(0.0f, 0.0f, 400.0f)));
    CHECK(IsNearTo(sites[1].position, Vec3(-2.0f, 0.0f, 350.0f)));
    CHECK(IsNearTo(sites[2].position, Vec3(2.0f, 0.0f, 300.0f)));
    settings.hormone.axilAngle = 0.0f;
    const auto along = plant.Find(settings, 1.0f);
    REQUIRE(along.Size() == 8);
    for (const PlantSite& site : along) {
        CHECK(IsNearTo(Vec3(site.position.x, site.position.y, 0.0f), Vec3()));
    }
}

// 가지를 빼도 남은 가지의 자리는 그대로다. 무작위 값도 그렇다.
TEST(PlantSites_KeepTheOthersWhenABranchGoes) {
    const auto build = [](SitePlant& plant, bool hasTwig) noexcept {
        BuildSmallPlant(plant.skeleton);
        if (!hasTwig) {
            (void)plant.skeleton.branches.TryRemoveAt(3, 1);
            CHECK(plant.skeleton.branchPoints.TryResize(plant.skeleton.branchPoints.Size() - 2));
            CHECK(plant.skeleton.points.TryResize(7));
        }

        plant.Finish();
    };
    SitePlant whole;
    SitePlant pruned;
    build(whole, true);
    build(pruned, false);
    auto settings = ParametricSites(40, PlantDistributionBasis::Branch);
    settings.parametric.scaleRandom = Interval<float>(0.5f, 2.0f);
    settings.parametric.axilAngleRandom = Interval<float>(-45.0f, 45.0f);
    settings.parametric.arrangement.type = PlantPhyllotaxyType::Whorled;
    REQUIRE(settings.orientation.turns.TryPushBack(
        {.axis = PlantTurnAxis::Roll, .angle = Interval<float>(-180.0f, 180.0f)}));
    const auto all = whole.Find(settings);
    const auto left = pruned.Find(settings);
    REQUIRE(all.Size() > left.Size() && SitesOnBranch(all, 3) == all.Size() - left.Size());
    bool isSame = true;
    for (usize at = 0; at < left.Size(); ++at) {
        isSame = isSame && IsSameSite(all[at], left[at]);
    }

    CHECK(isSame);
    settings.randomSeed = 7;
    const auto other = pruned.Find(settings);
    REQUIRE(!other.IsEmpty());
    CHECK(other[0].scale != left[0].scale);
}

// 아주 긴 가지에서도 끝을 알아본다.
TEST(PlantSites_FindTheTipOfAHugeBranch) {
    SitePlant plant;
    BuildLine(plant, Span<const Vec3>({Vec3(), Vec3(0.0f, 0.0f, 3.0e6f)}));
    auto settings = ParametricSites(4, PlantDistributionBasis::Branch);
    settings.parametric.arrangement.type = PlantPhyllotaxyType::Whorled;
    const auto sites = plant.Find(settings);
    REQUIRE(sites.Size() > 1);
    CHECK(IsNearTo(sites.Last().aim, Vec3(0.0f, 0.0f, 1.0f)));
    CHECK(sites[sites.Size() - 2].position.z < 2.9e6f);
}

TEST(PlantSites_ReportErrors) {
    SitePlant bare;
    BuildSmallPlant(bare.skeleton);
    bare.Finish();
    Array<PlantSite> sites(TestAllocator());
    const auto errorOf = [&](const SitePlant& plant, const PlantDistributionSettings& settings,
                             usize most) noexcept {
        auto found = FindPlantSites(settings, plant.Source(), 0.0f, most, nullptr, sites);
        CHECK(found || sites.IsEmpty());
        return found ? ErrorCode::None : found.Error();
    };
    CHECK(errorOf(bare, HormoneSites(10.0f), 100) == ErrorCode::NotReady);
    auto settings = ParametricSites(10, PlantDistributionBasis::Branch);
    CHECK(errorOf(bare, settings, 13) == ErrorCode::None && sites.Size() == 13);
    CHECK(errorOf(bare, settings, 12) == ErrorCode::CapacityExceeded);
    // 곱하면 무한대다.
    settings.parametric.scale = 10.0f;
    MakeFlat(settings.parametric.scaleCurve, 3.0e38f);
    CHECK(errorOf(bare, settings, 100) == ErrorCode::InvalidArgument);
    MakeFlat(settings.parametric.scaleCurve, 1.0f);
    settings.conditions.height.isActive = true;
    CHECK(errorOf(bare, settings, 100) == ErrorCode::None);
    settings.conditions.light.isActive = true;
    CHECK(errorOf(bare, settings, 100) == ErrorCode::NotReady);
    settings.conditions.light.isActive = false;
    PlantOrientationEntry light(TestAllocator());
    light.target.kind = PlantOrientationKind::LightOptimal;
    REQUIRE(settings.orientation.aims.TryPushBack(Move(light)));
    CHECK(errorOf(bare, settings, 100) == ErrorCode::NotReady);

    SitePlant pole;
    BuildGrownPole(pole);
    CHECK(errorOf(pole, HormoneSites(0.1f), 1000) == ErrorCode::CapacityExceeded);
    CHECK(errorOf(pole, HormoneSites(0.1f), 5000) == ErrorCode::None && sites.Size() >= 3999);

    auto source = CancelSource::Create(TestAllocator());
    REQUIRE(source);
    source.Value().Cancel();
    auto cancelled = FindPlantSites(HormoneSites(10.0f), pole.Source(), 0.0f, 1000, nullptr, sites,
                                    source.Value().Token());
    CHECK(!cancelled && cancelled.Error() == ErrorCode::Cancelled);
}

} // namespace rocks::test::plant_site_finding
