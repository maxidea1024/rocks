// 볼륨의 식생을 차이만큼 바꾸는 시험이다(Docs/Design/Foliage 13.7절, 13.11절 FL5c): 두 번 심어도
// 그대로, 바뀐 것만 고치기, 손으로 놓은 것과 다른 볼륨의 것 지키기, 칸 여럿, 읽기 전용, 되돌리기.
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "FoliageSpawnPlaceTestSupport.h"

#include <FoliageTools/Spawn/FoliageSpawnDifference.h>

namespace rocks::test::foliage_spawn_replace_tests_file {

namespace {

using namespace rocks::test::foliage_spawn_place;

// 3,000 cm 판 위의 볼륨 하나와, 한 변이 side개인 격자로 심는 틀이다.
struct ReplaceBench {
    ReplaceBench() noexcept {
        plate = place.bench.surface.AddPlate(0.0, 0.0, 3000.0);
        place.volume = SpawnVolumeAt<FoliageVolume>(
            Current(), BoxAt(Vec3d::Zero(), Vec3d(3000.0, 3000.0, 100.0)));
    }

    World& Current() noexcept {
        return place.Current();
    }

    // 가운데가 (x, y)이고 사이가 100 cm인 격자의 식물이다.
    FoliageSpawnedVolume Grow(int32 side, double x = 0.0, double y = 0.0) noexcept {
        FoliageSpawnedVolume out;
        out.volume = place.volume;
        out.types = place.paints.View();
        const double first = (side - 1) * -50.0;
        for (int32 index = 0; index < side * side; ++index) {
            const auto plant = place.Drop(PlacerBench::SpotAt(x + first + index % side * 100.0,
                                                              y + first + index / side * 100.0,
                                                              static_cast<uint32>(index)));
            CHECK(plant && out.plants.TryPushBack(*plant));
        }

        return out;
    }

    FoliageSpawnDifference Compare(const FoliageSpawnedVolume& wanted) noexcept {
        auto difference = FoliageSpawnDifference::Make(Current(), place.bench.sink,
                                                       Span<const FoliageSpawnedVolume>(&wanted, 1),
                                                       FoliagePaintSettings{});
        if (!difference) {
            platform::Fatal("The foliage difference could not be made");
        }

        return Move(difference.Value());
    }

    // 차이를 구해 심는다. 바뀐 것이 있었으면 참이다.
    bool Plant(const FoliageSpawnedVolume& wanted) noexcept {
        const FoliageSpawnDifference difference = Compare(wanted);
        FoliageStroke stroke = place.bench.Begin();
        auto replaced = stroke.Replace(Span<const FoliageSpawnedVolume>(&wanted, 1), difference);
        CHECK(replaced && replaced.Value().added == difference.added.Size() &&
              replaced.Value().removed == difference.removed.Size());
        auto finished = stroke.Finish();
        CHECK(finished);
        return finished && finished.Value();
    }

    usize CountOwn() noexcept {
        return CountOwned(Current(), AllKeys(place.bench), Current().GetEntityId(place.volume));
    }

    PlacerBench place;
    ObjectHandle plate;
};

} // namespace

// 심은 것은 볼륨의 것이 되고 바닥을 기억한다. 같은 것을 다시 심으면 아무것도 바뀌지 않는다.
TEST(FoliageTools_ReplantingTheSameForestChangesNothing) {
    ReplaceBench rig;
    const FoliageSpawnedVolume forest = rig.Grow(20);
    REQUIRE(rig.Plant(forest));
    CHECK(rig.place.bench.CountAll() == 400 && rig.CountOwn() == 400);
    const Array<FoliageInstance> planted = rig.place.bench.CopyAll();
    for (const FoliageInstanceKey& key : AllKeys(rig.place.bench)) {
        CHECK(PlaceOf(rig.Current(), key).z == 0.0);
        CHECK(ValueOf(rig.Current(), key).base != FoliageInstance::NoBase);
    }

    REQUIRE(rig.place.bench.surface.rig.Tick());
    const FoliageSpawnDifference again = rig.Compare(rig.Grow(20));
    CHECK(again.IsEmpty() && again.kept == 400 && again.refusedByLevel == 0);
    CHECK(!rig.Plant(rig.Grow(20)) && IsSame(rig.place.bench.CopyAll(), planted));
}

// 바뀐 식물만 지우고 심는다. 남은 것의 번호는 그대로다. 되돌리기 한 번으로 모두 돌아온다.
TEST(FoliageTools_OnlyTheDifferenceIsReplanted) {
    ReplaceBench rig;
    REQUIRE(rig.Plant(rig.Grow(10)));
    World& world = rig.Current();
    const Array<FoliageInstance> before = rig.place.bench.CopyAll();
    const Array<FoliageInstanceKey> keys = AllKeys(rig.place.bench);
    FoliageSpawnedVolume next = rig.Grow(10);
    // 하나는 빼고, 하나는 키우고, 하나는 기울이고, 하나는 옮긴다.
    next.plants[1].plant.scale = Vector3<float>(2.0f, 2.0f, 2.0f);
    next.plants[2].plant.flags ^= FoliageInstance::NoRandomYaw;
    next.plants[3].position.x += 1.0;
    REQUIRE(next.plants.TryRemoveAt(0));
    const FoliageSpawnDifference difference = rig.Compare(next);
    CHECK(difference.kept == 96 && difference.removed.Size() == 4 && difference.added.Size() == 3);
    REQUIRE(rig.Plant(next));
    CHECK(rig.place.bench.CountAll() == 99 && rig.CountOwn() == 99);
    usize standing = 0;
    for (const FoliageInstanceKey& key : keys) {
        standing += ValueOf(world, key).id == key.id ? 1 : 0;
    }

    CHECK(standing == 96 && rig.Compare(next).IsEmpty());
    REQUIRE(Replay(world, rig.place.bench.sink.changes, true));
    CHECK(IsSame(rig.place.bench.CopyAll(), before));
    REQUIRE(Replay(world, rig.place.bench.sink.changes, false));
    CHECK(rig.Compare(next).IsEmpty());
}

// 바닥이 달라진 식물은 다시 심는다. 자리는 같다.
TEST(FoliageTools_PlantsOnAnotherBaseAreReplanted) {
    ReplaceBench rig;
    REQUIRE(rig.Plant(rig.Grow(4)));
    FoliageSpawnedVolume next = rig.Grow(4);
    const ObjectHandle other = rig.place.bench.surface.AddPlate(-50.0);
    next.plants[0].base.component = other;
    next.plants[1].base = FoliageSurfaceBase{};
    next.plants[2].base.worldTransform.translation.x += 1.0;
    const FoliageSpawnDifference difference = rig.Compare(next);
    CHECK(difference.removed.Size() == 3 && difference.added.Size() == 3);
    REQUIRE(rig.Plant(next));
    CHECK(rig.Compare(next).IsEmpty() && rig.place.bench.CountAll() == 16);
}

// 손으로 칠한 것과 다른 볼륨이 심은 것은 그대로 둔다. 빈 숲은 이 볼륨의 것만 지운다.
TEST(FoliageTools_OtherPlantsSurviveReplanting) {
    ReplaceBench rig;
    REQUIRE(rig.place.bench.PaintOnce(1000.0, 1000.0) == BrushCount);
    const ObjectHandle first = rig.place.volume;
    REQUIRE(rig.Plant(rig.Grow(5)));
    rig.place.volume = SpawnVolumeAt<FoliageVolume>(
        rig.Current(), BoxAt(Vec3d::Zero(), Vec3d(3000.0, 3000.0, 100.0)));
    REQUIRE(rig.Plant(rig.Grow(6, 10.0)));
    CHECK(rig.place.bench.CountAll() == BrushCount + 25 + 36 && rig.CountOwn() == 36);
    REQUIRE(rig.Plant(rig.Grow(3, -20.0)));
    CHECK(rig.place.bench.CountAll() == BrushCount + 25 + 9 && rig.CountOwn() == 9);
    REQUIRE(rig.Plant(rig.Grow(0)));
    CHECK(rig.place.bench.CountAll() == BrushCount + 25 && rig.CountOwn() == 0);
    rig.place.volume = first;
    CHECK(rig.CountOwn() == 25 && !rig.Plant(rig.Grow(5)));
}

// 볼륨 둘을 한 획으로 바꾼다. 같은 볼륨을 두 번 넘기지 못한다.
TEST(FoliageTools_TwoVolumesAreReplacedTogether) {
    ReplaceBench rig;
    const ObjectHandle first = rig.place.volume;
    FoliageSpawnedVolume wanted[2];
    wanted[0] = rig.Grow(4);
    rig.place.volume = SpawnVolumeAt<FoliageVolume>(
        rig.Current(), BoxAt(Vec3d::Zero(), Vec3d(3000.0, 3000.0, 100.0)));
    wanted[1] = rig.Grow(3, 1000.0);
    const Span<const FoliageSpawnedVolume> both(wanted);
    StrokeBench& bench = rig.place.bench;
    auto difference =
        FoliageSpawnDifference::Make(rig.Current(), bench.sink, both, FoliagePaintSettings{});
    REQUIRE(difference && difference.Value().added.Size() == 25);
    FoliageStroke stroke = bench.Begin();
    REQUIRE(stroke.Replace(both, difference.Value()) && stroke.Finish());
    CHECK(bench.sink.recorded == 1 && rig.CountOwn() == 9 && bench.CountAll() == 25);
    rig.place.volume = first;
    CHECK(rig.CountOwn() == 16);

    wanted[1].volume = first;
    CHECK(FoliageSpawnDifference::Make(rig.Current(), bench.sink, both, FoliagePaintSettings{})
              .Error() == ErrorCode::InvalidArgument);
    FoliageSpawnDifference wrong;
    REQUIRE(wrong.added.TryPushBack(FoliageSpawnDifference::Addition{0, 16}));
    FoliageStroke refused = bench.Begin();
    CHECK(refused.Replace(both, wrong).Error() == ErrorCode::InvalidArgument);
}

// 숲이 여러 칸에 걸쳐도 칸마다 나뉘어 들어간다. 취소하면 새로 만든 칸까지 없어진다.
TEST(FoliageTools_ForestsSpreadOverCells) {
    ReplaceBench rig;
    (void)rig.place.bench.surface.AddPlate(0.0, 0.0, 20000.0);
    FoliageSpawnedVolume forest = rig.Grow(1);
    const FoliageSpawnedPlant seed = forest.plants[0];
    forest.plants.Clear();
    constexpr double Step = 1700.0;
    for (int32 index = 0; index < 100; ++index) {
        FoliageSpawnedPlant plant = seed;
        plant.position = Vec3d((index % 10 - 5) * Step, (index / 10 - 5) * Step, 0.0);
        REQUIRE(forest.plants.TryPushBack(plant));
    }

    StrokeBench& bench = rig.place.bench;
    const Span<const FoliageSpawnedVolume> wanted(&forest, 1);
    {
        const FoliageSpawnDifference difference = rig.Compare(forest);
        FoliageStroke stroke = bench.Begin();
        REQUIRE(stroke.Replace(wanted, difference));
        stroke.Cancel();
        CHECK(bench.CountAll() == 0 && bench.CountCells() == 0);
    }

    REQUIRE(rig.Plant(forest));
    CHECK(bench.CountCells() > 1 && bench.CountAll() == 100 && rig.Compare(forest).IsEmpty());
    for (const FoliageInstanceKey& key : AllKeys(bench)) {
        const Vec3d place = PlaceOf(rig.Current(), key);
        CHECK(math::Abs(place.x - math::Round(place.x / Step) * Step) < 0.01);
    }
}

// 읽기 전용 레벨의 것은 지우지도 심지도 않고 센다. 기록하지 못하면 모두 그대로다.
TEST(FoliageTools_ReplantingRespectsTheLevel) {
    ReplaceBench rig;
    REQUIRE(rig.Plant(rig.Grow(4)));
    StrokeBench& bench = rig.place.bench;
    const Array<FoliageInstance> before = bench.CopyAll();
    const FoliageSpawnedVolume next = rig.Grow(4, 50.0);
    bench.sink.canEdit = false;
    const FoliageSpawnDifference refused = rig.Compare(next);
    CHECK(refused.IsEmpty() && refused.refusedByLevel == 32);
    const FoliageSpawnDifference same = rig.Compare(rig.Grow(4));
    CHECK(same.kept == 16 && same.refusedByLevel == 0);
    bench.sink.canEdit = true;

    const FoliageSpawnDifference difference = rig.Compare(next);
    bench.sink.canPrepare = false;
    FoliageStroke stroke = bench.Begin();
    REQUIRE(stroke.Replace(Span<const FoliageSpawnedVolume>(&next, 1), difference));
    CHECK(stroke.Finish().Error() == ErrorCode::OutOfMemory);
    CHECK(IsSame(bench.CopyAll(), before) && rig.Compare(rig.Grow(4)).IsEmpty());
}

} // namespace rocks::test::foliage_spawn_replace_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
