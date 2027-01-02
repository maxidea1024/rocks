// 모의한 숲을 땅에 내리는 시험이다(Docs/Design/Foliage 13.7절, 13.11절 FL5c): 볼륨의 상자, 광선,
// 면 필터와 규칙, 감쇠, 막는 볼륨, 옛 식생 지나가기, 난수.
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "FoliageSpawnPlaceTestSupport.h"
#include "FoliageTerrainTestSupport.h"

#include <Base/InitializerList.h>

namespace rocks::test::foliage_spawn_placer_tests_file {

namespace {

using namespace rocks::test::foliage_spawn_place;

// y축 둘레로 degrees만큼 기울인다.
Quatd TiltedBy(double degrees) noexcept {
    return Rotator<double>(degrees, 0.0, 0.0).ToQuaternion();
}

FoliageSpawnBox MakeBox(const Vec3d& center, const Vec3d& half,
                        const Quatd& rotation = Quatd::Identity()) noexcept {
    FoliageSpawnBox box;
    box.center = center;
    box.half = half;
    for (Vec3d& axis : box.axes) {
        axis = rotation.RotateVector(axis);
    }

    return box;
}

// 길이가 chance로 늘 같은 커브다.
bool SetFlatCurve(TangentCurve& curve, float chance) noexcept {
    curve.Reset();
    return curve.TryAddKey(0.0f, chance).IsOk();
}

} // namespace

// 상자를 지나는 수직선의 범위다. 넓혀도 위아래로는 커지지 않는다.
TEST(FoliageTools_SpawnBoxClipsTheVerticalLine) {
    const FoliageSpawnBox box = MakeBox(Vec3d(10.0, 20.0, 30.0), Vec3d(100.0, 200.0, 50.0));
    const auto inside = box.ClipVertical(100.0, -170.0);
    REQUIRE(inside && inside->min == -20.0 && inside->max == 80.0);
    CHECK(!box.ClipVertical(111.0, 20.0) && !box.ClipVertical(10.0, 221.0));
    const auto grown = box.ClipVertical(111.0, 20.0, 5.0);
    REQUIRE(grown && grown->min == -20.0 && grown->max == 80.0);
    CHECK(box.Area().min == Vec2d(-90.0, -180.0) && box.Area().max == Vec2d(110.0, 220.0));
    // 두 반 크기 가운데 큰 쪽이 1이다.
    CHECK(IsNear(box.DistanceRatio(110.0, 20.0), 0.5) && box.DistanceRatio(10.0, 20.0) == 0.0);
    CHECK(box.DistanceRatio(10.0, 5000.0) == 1.0);
    CHECK(box.HasInside() && !MakeBox(Vec3d::Zero(), Vec3d(1.0, 0.0, 1.0)).HasInside());

    // 45도 기울이면 가운데에서 대각선이 되고, 옆 모서리에서 한 점이 된다.
    const FoliageSpawnBox tilted =
        MakeBox(Vec3d::Zero(), Vec3d(100.0, 100.0, 100.0), TiltedBy(45.0));
    const double corner = 100.0 * math::Sqrt(2.0);
    const auto middle = tilted.ClipVertical(0.0, 0.0);
    REQUIRE(middle && IsNear(middle->min, -corner) && IsNear(middle->max, corner));
    const auto side = tilted.ClipVertical(corner - 1.0, 0.0);
    REQUIRE(side && IsNear(side->max, 1.0) && IsNear(side->min, -1.0));
    CHECK(!tilted.ClipVertical(corner + 1.0, 0.0));
}

// 비탈에서도 모의가 정한 자리에 그대로 내린다. 볼륨 밖의 땅과 볼륨 밖의 자리는 심지 않는다.
TEST(FoliageTools_SpotsDropStraightDown) {
    PlacerBench rig;
    const ObjectHandle plate = rig.bench.surface.AddPlate(0.0, 0.0, 200.0, {}, 0.5f);
    const auto plant = rig.Drop(PlacerBench::SpotAt(40.0, -30.0));
    REQUIRE(plant);
    CHECK(IsNear(plant->position.x, 40.0) && IsNear(plant->position.y, -30.0) &&
          IsNear(plant->position.z, 20.0));
    CHECK(plant->base.component == plate && plant->level == rig.Current().PersistentLevel());
    CHECK(plant->type == 0 && plant->plant.scale == Vector3<float>(1.0f, 1.0f, 1.0f));
    CHECK((plant->plant.flags & FoliageInstance::AlignToNormal) != 0);
    CHECK(!rig.Lands(101.0) && !rig.Lands(0.0, -101.0));
    const auto big = rig.Drop(PlacerBench::SpotAt(0.0, 0.0, 0, 2.5f));
    CHECK(big && big->plant.scale == Vector3<float>(2.5f, 2.5f, 2.5f));
}

// 볼륨의 바닥을 땅에 딱 맞추거나 조금 띄워도 심긴다. 땅이 더 아래면 심지 않는다.
TEST(FoliageTools_VolumeFlushWithTheGroundStillPlants) {
    PlacerBench rig;
    (void)rig.bench.surface.AddPlate(-100.0);
    CHECK(rig.Lands(0.0));
    PlacerBench hovering;
    (void)hovering.bench.surface.AddPlate(-100.5);
    CHECK(hovering.Lands(0.0));
    PlacerBench high;
    (void)high.bench.surface.AddPlate(-102.0);
    CHECK(!high.Lands(0.0));
}

// 기울인 볼륨은 그 안의 땅에만 심는다.
TEST(FoliageTools_TiltedVolumePlantsInsideItself) {
    PlacerBench rig;
    (void)rig.bench.surface.AddPlate(0.0, 0.0, 1000.0);
    rig.volume = SpawnVolumeAt<FoliageVolume>(
        rig.Current(), BoxAt(Vec3d::Zero(), Vec3d(500.0, 500.0, 50.0), TiltedBy(45.0)));
    // 얇은 판이 땅을 지나는 띠의 반 폭은 50 ÷ sin 45° = 70.7 cm다.
    CHECK(rig.Lands(65.0) && rig.Lands(-65.0) && rig.Lands(0.0, 490.0));
    CHECK(!rig.Lands(75.0) && !rig.Lands(-75.0) && !rig.Lands(0.0, 510.0));
}

// 볼륨의 필터가 받지 않는 면은 지나가고, 종류의 높이와 기울기를 지킨다.
TEST(FoliageTools_SpotsFollowFilterAndRules) {
    PlacerBench rig;
    (void)rig.bench.surface.AddPlate(0.0, 0.0, 200.0, {}, 1.0f);
    CHECK(rig.Lands(20.0));
    rig.EditVolume([](FoliageVolume& value) noexcept { value.allowStaticMesh = false; });
    CHECK(!rig.Lands(20.0));
    rig.EditVolume([](FoliageVolume& value) noexcept { value.allowStaticMesh = true; });
    rig.SetRules([](FoliageTypeStaticMesh& type) noexcept {
        type.groundSlopeAngle = Interval<float>{0.0f, 40.0f};
    });
    CHECK(!rig.Lands(20.0));
    rig.SetRules([](FoliageTypeStaticMesh& type) noexcept {
        type.groundSlopeAngle = Interval<float>{0.0f, 50.0f};
        type.height = Interval<float>{-10.0f, 30.0f};
    });
    CHECK(rig.Lands(20.0) && !rig.Lands(40.0) && !rig.Lands(-20.0));
}

// 감쇠 커브의 확률만큼 남는다. 커브에 키가 없으면 가장자리로 갈수록 준다.
TEST(FoliageTools_FalloffThinsTheForest) {
    PlacerBench rig;
    (void)rig.bench.surface.AddPlate(0.0);
    CHECK(rig.CountLanded(50.0) == 1000);
    FoliageSpawnTypeValues& values = rig.plan.types[0];
    values.useFalloffCurve = true;
    CHECK(rig.CountLanded(0.0) == 1000 && rig.CountLanded(100.0) == 0);
    const usize middle = rig.CountLanded(75.0);
    CHECK(middle > 190 && middle < 310);
    REQUIRE(SetFlatCurve(values.falloffCurve, 0.6f));
    const usize flat = rig.CountLanded(75.0);
    CHECK(flat > 540 && flat < 660);
}

// 막는 볼륨은 면보다 위에서 자리를 지나면 막는다. 땅속에 묻힌 것과 볼륨보다 높은 것은 막지
// 않는다. 나무의 줄기까지 비운다.
TEST(FoliageTools_BlockersKeepTheirPlaceEmpty) {
    for (const double z : {0.0, 60.0, 20.0}) {
        PlacerBench rig;
        (void)rig.bench.surface.AddPlate(0.0);
        (void)SpawnVolumeAt<FoliageBlockingVolume>(
            rig.Current(), BoxAt(Vec3d(0.0, 0.0, z), Vec3d(20.0, 20.0, 20.0)));
        CHECK(!rig.Lands(0.0) && !rig.Lands(45.0) && rig.Lands(55.0));
        // 두 배로 자란 줄기는 60 cm까지 닿는다.
        CHECK(!rig.Lands(55.0, 0.0, 2.0f) && rig.Lands(85.0, 0.0, 2.0f));
    }

    for (const double z : {-25.0, 130.0}) {
        PlacerBench rig;
        (void)rig.bench.surface.AddPlate(0.0);
        (void)SpawnVolumeAt<FoliageBlockingVolume>(
            rig.Current(), BoxAt(Vec3d(0.0, 0.0, z), Vec3d(20.0, 20.0, 20.0)));
        CHECK(rig.Lands(0.0) && rig.Lands(25.0));
    }
}

// 대상을 정한 막는 볼륨은 그것만 막는다. 대상이 없어졌으면 아무것도 막지 않는다.
TEST(FoliageTools_BlockersWithATargetBlockOnlyIt) {
    PlacerBench rig;
    World& world = rig.Current();
    (void)rig.bench.surface.AddPlate(0.0);
    const ObjectHandle first = rig.volume;
    const ObjectHandle second = SpawnVolumeAt<FoliageVolume>(world, Transform{});
    const ObjectHandle blocker = SpawnVolumeAt<FoliageBlockingVolume>(world, Transform{});
    auto ref = world.MakeEntityRef(FoliageAllocator(), first, world.PersistentLevel());
    REQUIRE(ref);
    REQUIRE(world.With<FoliageBlockingVolume>(blocker, [&ref](FoliageBlockingVolume& value) {
        return value.targetVolume.Assign(ref.Value());
    }));
    CHECK(!rig.Lands(0.0));
    rig.volume = second;
    CHECK(rig.Lands(0.0));
    REQUIRE(world.DestroyActor(first) && rig.bench.surface.rig.Tick());
    CHECK(rig.Lands(0.0));
    REQUIRE(world.With<FoliageBlockingVolume>(blocker, [](FoliageBlockingVolume& value) noexcept {
        value.targetVolume.entity = Guid{};
    }));
    CHECK(!rig.Lands(0.0));
    // 지운 막는 볼륨은 다음 Tick을 기다리지 않고 비킨다.
    REQUIRE(world.DestroyActor(blocker));
    CHECK(rig.Lands(0.0));
}

// 막는 볼륨의 감쇠는 가운데를 막고 가장자리에 남긴다.
TEST(FoliageTools_BlockerFalloffKeepsTheBorder) {
    PlacerBench rig;
    (void)rig.bench.surface.AddPlate(0.0);
    const ObjectHandle blocker = SpawnVolumeAt<FoliageBlockingVolume>(rig.Current(), Transform{});
    REQUIRE(rig.Current().With<FoliageBlockingVolume>(
        blocker, [](FoliageBlockingVolume& value) noexcept { value.useFalloffCurve = true; }));
    CHECK(rig.CountLanded(0.0) == 0 && rig.CountLanded(100.0) == 1000);
    const usize near = rig.CountLanded(25.0);
    const usize far = rig.CountLanded(75.0);
    CHECK(near > 0 && near < far && far < 1000);
}

// 이 볼륨이 심은 나무는 없는 셈 친다. 손으로 놓은 것과 다른 볼륨의 것은 자리를 차지한다.
TEST(FoliageTools_OwnPlantsDoNotBlockTheirSuccessors) {
    PlacerBench rig;
    World& world = rig.Current();
    const ObjectHandle plate = rig.bench.surface.AddPlate(0.0);
    const ObjectHandle cell = rig.bench.surface.AddTree(Vec3d::Zero(), plate);
    rig.SetRules([](FoliageTypeStaticMesh& type) noexcept { type.collisionWithWorld = true; });
    rig.EditVolume([](FoliageVolume& value) noexcept { value.allowFoliage = true; });
    Array<FoliageInstanceKey> keys(FoliageAllocator());
    REQUIRE(world.With<FoliageCellComponent>(cell, [&](const FoliageCellComponent& value) {
        return keys.TryPushBack(FoliageInstanceKey{cell, 0, value.Blocks()[0].instances[0].id});
    }));
    // 나무의 충돌은 20 cm 상자다. 그 꼭대기에 선다.
    const auto above = rig.Drop(PlacerBench::SpotAt(0.0, 0.0));
    CHECK(!above || above->position.z > 5.0);
    REQUIRE(OwnAll(world, keys, Guid{7, 7}));
    const auto others = rig.Drop(PlacerBench::SpotAt(0.0, 0.0));
    CHECK(others.HasValue() == above.HasValue());
    REQUIRE(OwnAll(world, keys, world.GetEntityId(rig.volume)));
    const auto through = rig.Drop(PlacerBench::SpotAt(0.0, 0.0));
    CHECK(through && IsNear(through->position.z, 0.0) && through->base.component == plate);

    // 면으로 받지 않아도 겹침 검사는 나무를 본다.
    rig.EditVolume([](FoliageVolume& value) noexcept { value.allowFoliage = false; });
    CHECK(rig.Lands(0.0));
    REQUIRE(OwnAll(world, keys, Guid{7, 7}));
    CHECK(!rig.Lands(0.0));
}

// 지형 layer의 가중치만큼 심고, 놓을 수 없는 layer에는 심지 않는다.
TEST(FoliageTools_SpotsFollowTheTerrainLayers) {
    PlacerBench rig;
    REQUIRE(!foliage_terrain::SpawnTerrain(rig.Current(), true, 128).IsNull());
    rig.volume = SpawnVolumeAt<FoliageVolume>(
        rig.Current(), BoxAt(Vec3d(350.0, 350.0, 0.0), Vec3d(300.0, 300.0, 100.0)));
    const auto exclude = [&rig](const AssetId& layer) noexcept {
        rig.SetRules([&layer](FoliageTypeStaticMesh& type) noexcept {
            auto& layers = type.exclusionTerrainLayers;
            CHECK(layers.TryEmplaceBack(layers.GetAllocator()) &&
                  layers[0].TryAssign(layer, StringView()));
        });
    };
    exclude(foliage_terrain::RockLayer);
    CHECK(rig.Lands(450.0, 450.0));
    exclude(foliage_terrain::GrassLayer);
    CHECK(!rig.Lands(450.0, 450.0));

    rig.SetRules([](FoliageTypeStaticMesh& type) noexcept {
        auto& layers = type.terrainLayers;
        CHECK(layers.TryEmplaceBack(layers.GetAllocator()) &&
              layers[0].TryAssign(foliage_terrain::GrassLayer, StringView()));
    });
    usize landed = 0;
    for (uint32 number = 0; number < 1000; ++number) {
        landed += rig.Drop(PlacerBench::SpotAt(450.0, 450.0, number)).HasValue() ? 1 : 0;
    }

    CHECK(landed > 430 && landed < 570);
}

// 같은 식물은 묻는 차례와 상관없이 같은 값이다. 같은 타일을 여러 번 놓아도 나무의 방향은 다르다.
TEST(FoliageTools_SpotsDrawTheirOwnRandomValues) {
    PlacerBench rig;
    (void)rig.bench.surface.AddPlate(0.0);
    const auto loose = [](FoliageTypeStaticMesh& type) noexcept {
        type.zOffset = Interval<float>{0.0f, 10.0f};
        type.randomPitchAngle = 20.0f;
    };
    rig.SetRules(loose);
    const auto first = rig.Drop(PlacerBench::SpotAt(0.0, 0.0, 3));
    REQUIRE(first);
    REQUIRE(rig.Drop(PlacerBench::SpotAt(0.0, 0.0, 4)));
    const auto again = rig.Drop(PlacerBench::SpotAt(0.0, 0.0, 3));
    REQUIRE(again && again->plant == first->plant && again->position == first->position);
    CHECK(first->plant.zOffset > 0.0f && first->plant.zOffset < 10.0f);

    FoliageSpawnSpot moved = PlacerBench::SpotAt(0.0, 0.0, 3);
    moved.tile = IntVec2(1, 0);
    const auto elsewhere = rig.Drop(moved);
    CHECK(elsewhere && elsewhere->plant.preAlignRotation != first->plant.preAlignRotation);
    // 감쇠를 켜도 다른 규칙의 난수는 그대로다.
    rig.plan.types[0].useFalloffCurve = true;
    const auto thinned = rig.Drop(PlacerBench::SpotAt(0.0, 0.0, 3));
    CHECK(thinned && thinned->plant == first->plant);
    rig.SetRules([](FoliageTypeStaticMesh& type) noexcept { type.randomYaw = false; });
    const auto straight = rig.Drop(PlacerBench::SpotAt(0.0, 0.0, 3));
    CHECK(straight && (straight->plant.flags & FoliageInstance::NoRandomYaw) != 0);
}

} // namespace rocks::test::foliage_spawn_placer_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
