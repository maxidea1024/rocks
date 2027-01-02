// 접붙이기의 고르기와 빛, 이어 키우기의 시험이다(Docs/Design/Foliage 17.20절).
#include "../Private/Growth/PlantLightEstimate.h"
#include "PlantGraftTestSupport.h"
#include "PlantGrowingTestSupport.h"

namespace rocks::test::plant_graft_placing {

namespace {

using namespace plant_graft;

PlantGraftDistributorSettings SettingsWith(int32 density) noexcept {
    PlantGraftDistributorSettings settings(TestAllocator());
    settings.distribution = ParametricSites(density, PlantDistributionBasis::Branch);
    settings.isLightEstimated = false;
    return settings;
}

// 나무에 sources를 붙인 결과다.
struct Grafted {
    Grafted(const PlantGraftDistributorSettings& settings, const GraftPlant& host,
            Span<const PlantGraftSource> sources, WorkerScheduler* scheduler = nullptr) noexcept
        : skeleton(TestAllocator()) {
        CHECK(GraftPlants(settings, sources, host.skeleton, host.tree, scheduler, skeleton));
        CHECK(plant_body::IsValidSkeleton(skeleton));
    }

    PlantSkeleton skeleton;
};

PlantGraftSource MaskSource() noexcept {
    return {};
}

// 세대가 1인 가지가 여럿인 나무를 해마다 키운다.
void GrowTwig(GraftPlant& plant, int32 years) noexcept {
    plant_growing::PlantSeed(plant.skeleton);
    PlantGrowerSettings settings(TestAllocator());
    settings.growthCycles = years;
    CHECK(GrowPlants(settings, {}, plant.skeleton));
    plant.Finish();
}

} // namespace

// 뼈대 하나의 식물마다 후보 하나이고, 가리개와 짧은 식물과 빈 뼈대를 가린다.
TEST(PlantGraftPlacing_ChoosesAmongPlants) {
    GraftBed bed;
    const PlantGraftDistributorSettings settings = SettingsWith(40);
    GraftPlant none;
    none.Finish();
    GraftPlant shortOne;
    const uint32 only[] = {AddPoint(shortOne.skeleton, Vec3())};
    AddBranch(shortOne.skeleton, 1, 0, 1, 1, only);
    shortOne.Finish();
    CHECK(!HasPlantToGraft({}));
    const PlantGraftSource useless[] = {MaskSource(), none.Source(), shortOne.Source()};
    CHECK(!HasPlantToGraft(useless));
    CHECK(IsSameGraftedPlant(Grafted(settings, bed.host, useless).skeleton, bed.host.skeleton));

    // 둘째 나무는 가지가 하나뿐이라 붙은 가지의 수로 알아본다.
    const uint32 stick[] = {AddPoint(bed.twig.skeleton, Vec3()),
                            AddPoint(bed.twig.skeleton, Vec3(0.0f, 0.0f, 10.0f))};
    AddBranch(bed.twig.skeleton, 4, 0, 4, 1, stick);
    FillGrowth(bed.twig.skeleton, 5000, 3);
    bed.Finish();
    const PlantGraftSource twigs[] = {bed.twig.Source()};
    CHECK(HasPlantToGraft(twigs));
    const Grafted all(settings, bed.host, twigs);
    usize forks = 0;
    usize trunks = 0;
    for (usize at = bed.host.skeleton.branches.Size(); at < all.skeleton.branches.Size(); ++at) {
        const bool isSide = all.skeleton.branches[at].parentNumber > 4;
        forks += isSide ? 1 : 0;
        trunks += isSide ? 0 : 1;
    }

    CHECK(forks > 0 && trunks > forks / 2);

    // 가리개를 더하면 그만큼 빈 자리가 생긴다.
    const PlantGraftSource masked[] = {bed.twig.Source(), MaskSource(), MaskSource()};
    const Grafted some(settings, bed.host, masked);
    CHECK(some.skeleton.branches.Size() > bed.host.skeleton.branches.Size() &&
          some.skeleton.branches.Size() < all.skeleton.branches.Size());
}

// 조건은 항목의 것이다. 끝에는 끝의 항목만 간다.
TEST(PlantGraftPlacing_PicksByConditions) {
    GraftBed bed;
    PlantGraftDistributorSettings settings = SettingsWith(5);
    settings.distribution.conditions.tip.isActive = true;
    PlantGraftSource atTips = bed.twig.Source();
    atTips.conditions.isTip = true;
    PlantGraftSource elsewhere = MaskSource();
    elsewhere.conditions.isTip = false;
    const PlantGraftSource sources[] = {atTips, elsewhere};
    const Grafted grafted(settings, bed.host, sources);
    // 나무의 가지 넷이 모두 이어지고 다른 자리는 비었다.
    for (usize at = 0; at < 4; ++at) {
        CHECK(grafted.skeleton.branches[at].pointCount ==
              bed.host.skeleton.branches[at].pointCount + 2);
    }

    CHECK(grafted.skeleton.branches.Size() == 4 + 4 * 2);
}

TEST(PlantGraftPlacing_RefusesMixedGrowthAndBadSettings) {
    GraftBed grown;
    GraftBed bare(false);
    PlantGraftDistributorSettings settings = SettingsWith(5);
    PlantSkeleton result(TestAllocator());
    const PlantGraftSource bareTwig = bare.twig.Source();
    const PlantGraftSource grownTwig = grown.twig.Source();
    const auto graft = [&](const PlantGraftSource& source, const GraftPlant& host,
                           const CancelToken& cancel = {}) noexcept {
        return GraftPlants(settings, Span<const PlantGraftSource>(&source, 1), host.skeleton,
                           host.tree, nullptr, result, cancel);
    };
    CHECK(graft(bareTwig, grown.host).Error() == ErrorCode::NotReady);
    CHECK(graft(grownTwig, bare.host).Error() == ErrorCode::NotReady);
    CHECK(graft(bareTwig, bare.host));
    CHECK(graft(grownTwig, grown.host));
    settings.radiusMatch = 2.0f;
    CHECK(graft(grownTwig, grown.host).Error() == ErrorCode::InvalidArgument);
    settings.radiusMatch = 1.0f;
    auto cancel = CancelSource::Create(TestAllocator());
    REQUIRE(cancel);
    cancel.Value().Cancel();
    CHECK(graft(grownTwig, grown.host, cancel.Value().Token()).Error() == ErrorCode::Cancelled);
    // 빈 나무에는 붙일 것이 없다.
    GraftPlant none;
    none.Finish();
    CHECK(graft(grownTwig, none) && result.points.IsEmpty());
}

// 점의 한도를 메모리를 잡기 전에 본다.
TEST(PlantGraftPlacing_StopsAtTheLimit) {
    GraftBed bed(false);
    GraftPlant large;
    Array<uint32> points(TestAllocator());
    for (uint32 at = 0; at < 300000; ++at) {
        const float height = static_cast<float>(at) * 0.01f;
        REQUIRE(points.TryPushBack(AddPoint(large.skeleton, Vec3(0.0f, 0.0f, height))));
    }

    AddBranch(large.skeleton, 1, 0, 1, 1, points.View());
    large.Finish();
    PlantSkeleton result(TestAllocator());
    const PlantGraftSource source = large.Source();
    CHECK(GraftPlants(SettingsWith(5), Span<const PlantGraftSource>(&source, 1), bed.host.skeleton,
                      bed.host.tree, nullptr, result)
              .Error() == ErrorCode::CapacityExceeded);
}

// 상자 꼴의 나무다: 껍질에서 1, 가운데에서 0이고, 높이의 비율을 곱한다.
TEST(PlantGraftPlacing_EstimatesLightFromTheShape) {
    PlantSkeleton skeleton(TestAllocator());
    // 땅이 높이 1000에 있다. 가지의 끝 여덟이 한 변 200인 상자의 꼭짓점이고 줄기는 그 가운데로
    // 선다.
    const uint32 trunk[] = {AddPoint(skeleton, Vec3(0.0f, 0.0f, 1000.0f)),
                            AddPoint(skeleton, Vec3(0.0f, 0.0f, 1100.0f)),
                            AddPoint(skeleton, Vec3(0.0f, 0.0f, 1200.0f))};
    AddBranch(skeleton, 1, 0, 1, 1, trunk);
    for (uint32 corner = 0; corner < 8; ++corner) {
        const Vec3 place(corner & 1 ? 100.0f : -100.0f, corner & 2 ? 100.0f : -100.0f,
                         corner & 4 ? 1200.0f : 1000.0f);
        const uint32 points[] = {trunk[1], AddPoint(skeleton, place)};
        AddBranch(skeleton, corner + 2, 1, 1, 2, points);
    }

    plant_body::AddGrowth(skeleton);
    for (PlantBudGrowth& bud : skeleton.growth) {
        bud.light.collision = 0.5f;
        bud.status.isTriggered = true;
        bud.directions.lightOptimal = Vec3(1.0f, 0.0f, 0.0f);
    }

    // 줄기에서는 가운데 점만 싹트지 않았다.
    skeleton.growth[1].status.isTriggered = false;
    const CancelToken cancel;
    REQUIRE(EstimatePlantLight({TestAllocator(), nullptr, cancel}, skeleton));
    const auto light = [&](usize point) noexcept { return skeleton.growth[point].light; };
    CHECK(IsNearTo(light(0).available, 0.0f) && IsNearTo(light(1).available, 0.0f) &&
          IsNearTo(light(2).available, 1.0f));
    for (usize corner = 0; corner < 8; ++corner) {
        CHECK(IsNearTo(light(3 + corner).available, corner & 4 ? 1.0f : 0.0f));
        // 눈이 모두 싹튼 가지는 모든 눈의 평균이다.
        CHECK(IsNearTo(light(3 + corner).branch, corner & 4 ? 1.0f : 0.0f));
        CHECK(light(3 + corner).collision == 0.0f);
    }

    // 줄기는 가지 여덟의 값(0 넷, 1 넷)과 제 눈의 0에서 가장 작은 하나를 빼고 평균한다.
    CHECK(IsNearTo(light(0).branch, 0.5f) && light(0).branch == light(2).branch);
    CHECK(skeleton.growth[0].directions.lightOptimal == Vec3(1.0f, 0.0f, 0.0f));
}

// 납작하면 껍질의 값이, 높이가 같으면 높이의 비율이 1이다.
TEST(PlantGraftPlacing_EstimatesLightOfFlatPlants) {
    const CancelToken cancel;
    const PlantBodyWork work{TestAllocator(), nullptr, cancel};
    PlantSkeleton pole(TestAllocator());
    plant_body::BuildPole(pole, 3);
    REQUIRE(EstimatePlantLight(work, pole));
    CHECK(pole.growth.IsEmpty());
    plant_body::AddGrowth(pole);
    REQUIRE(EstimatePlantLight(work, pole));
    CHECK(pole.growth[0].light.available == 0.0f && pole.growth[1].light.available == 0.5f &&
          pole.growth[2].light.available == 1.0f);
    for (PlantPoint& point : pole.points) {
        point.position = Vec3(point.position.z, 0.0f, 50.0f);
    }

    REQUIRE(EstimatePlantLight(work, pole));
    for (const PlantBudGrowth& bud : pole.growth) {
        CHECK(bud.light.available == 1.0f && bud.light.branch == 1.0f);
    }

    PlantSkeleton empty(TestAllocator());
    CHECK(EstimatePlantLight(work, empty));
}

// 켜면 모양에서 어림하고, 끄면 자랄 때의 빛을 그대로 쓴다.
TEST(PlantGraftPlacing_EstimatesLightOnlyWhenAsked) {
    GraftBed bed;
    for (PlantBudGrowth& bud : bed.host.skeleton.growth) {
        bud.light.available = 7.0f;
    }

    PlantGraftDistributorSettings settings = SettingsWith(3);
    const PlantGraftSource source = bed.twig.Source();
    const Span<const PlantGraftSource> sources(&source, 1);
    const Grafted kept(settings, bed.host, sources);
    settings.isLightEstimated = true;
    const Grafted estimated(settings, bed.host, sources);
    CHECK(kept.skeleton.growth[0].light.available == 7.0f);
    CHECK(estimated.skeleton.points == kept.skeleton.points);
    for (const PlantBudGrowth& bud : estimated.skeleton.growth) {
        CHECK(bud.light.available >= 0.0f && bud.light.available <= 1.0f);
    }
}

// 진짜로 키운 나무끼리 붙이고, 이어 붙이고, 더 키운다. 스레드의 수와 상관없이 같다.
TEST(PlantGraftPlacing_GrownPlantsGoOnGrowing) {
    GraftPlant host;
    GraftPlant twig;
    GrowTwig(host, 8);
    GrowTwig(twig, 4);
    WorkerScheduler scheduler(TestAllocator());
    WorkerSchedulerConfig config;
    config.workerCount = 3;
    REQUIRE(scheduler.Start(config));
    PlantGraftDistributorSettings settings = SettingsWith(6);
    settings.isLightEstimated = true;
    const PlantGraftSource source = twig.Source();
    const Span<const PlantGraftSource> sources(&source, 1);
    for (usize round = 0; round < 2; ++round) {
        const uint32 age = host.skeleton.branches[0].plantAge;
        Grafted alone(settings, host, sources);
        // 네 해 자란 작은 나무다.
        CHECK(alone.skeleton.branches[0].plantAge == age + 4);
        const Grafted shared(settings, host, sources, &scheduler);
        CHECK(IsSameGraftedPlant(alone.skeleton, shared.skeleton));
        CHECK(alone.skeleton.points.Size() > host.skeleton.points.Size() &&
              HasDistinctKeys(alone.skeleton));
        host.skeleton = Move(alone.skeleton);
        host.Finish();
    }

    PlantGrowerSettings growing(TestAllocator());
    growing.growthCycles = 2;
    PlantSkeleton older(TestAllocator());
    REQUIRE(older.CopyFrom(host.skeleton));
    REQUIRE(GrowPlants(growing, {}, older));
    CHECK(plant_body::IsValidSkeleton(older) && older.points.Size() > host.skeleton.points.Size());
    CHECK(older.branches[0].plantAge == host.skeleton.branches[0].plantAge + 2);
}

} // namespace rocks::test::plant_graft_placing
