// 식생 볼륨과 식생이 기억하는 볼륨의 시험이다(Docs/Design/Foliage 13.5절, 13.6절, 13.11절 FL5b):
// 등록과 기본값, 막는 볼륨의 대상, 줄의 변경과 되돌리기, 정리, 쿠킹.
#include <Base/Compiler.h>
#include <Base/InitializerList.h>

#if ROCKS_WITH_EDITOR_DATA
#include "../Private/Stroke/FoliageStrokeEdits.h"
#include "FoliageCellCookTestSupport.h"
#include "FoliageEditTestSupport.h"

#include <Foliage/Volumes/FoliageBlockingVolume.generated.h>
#include <Foliage/Volumes/FoliageBlockingVolume.h>
#include <Foliage/Volumes/FoliageVolume.generated.h>
#include <Foliage/Volumes/FoliageVolume.h>
#include <Foliage/Volumes/FoliageVolumeBox.generated.h>
#include <FoliageTools/Edit/FoliageCleanup.h>
#include <World/Primitives/ShapeLineList.h>

namespace rocks::test::foliage_volume_tests_file {

namespace {

using namespace rocks::test::foliage_edit;

// 에셋이 없는 스포너의 번호다.
constexpr uint64 ForestId = 5650;

template <class VolumeType>
ObjectHandle SpawnVolume(World& world) noexcept {
    auto volume =
        world.SpawnActor<VolumeType>(SpawnParams::At(Transform{}, world.PersistentLevel()));
    CHECK(volume);
    return volume ? volume.Value() : ObjectHandle{};
}

} // namespace

// 놓으면 등록되고 지우면 빠진다. 다른 종류의 목록에는 들지 않는다.
TEST(FoliageTools_VolumesAreRegistered) {
    StrokeBench bench;
    World& world = bench.Current();
    const FoliageWorldSubsystem& foliage = bench.surface.rig.Foliage();
    CHECK(foliage.Volumes().IsEmpty() && foliage.BlockingVolumes().IsEmpty());
    const ObjectHandle volume = SpawnVolume<FoliageVolume>(world);
    const ObjectHandle blocker = SpawnVolume<FoliageBlockingVolume>(world);
    REQUIRE(foliage.Volumes().Size() == 1 && foliage.BlockingVolumes().Size() == 1);
    CHECK(foliage.Volumes()[0] == volume && foliage.BlockingVolumes()[0] == blocker);

    REQUIRE(world.DestroyActor(volume) && bench.surface.rig.Tick());
    CHECK(foliage.Volumes().IsEmpty() && foliage.BlockingVolumes().Size() == 1);
}

// 레벨을 내리면 그 레벨의 볼륨만 빠진다.
TEST(FoliageTools_VolumesLeaveWithTheirLevel) {
    StrokeBench bench;
    World& world = bench.Current();
    const FoliageWorldSubsystem& foliage = bench.surface.rig.Foliage();
    const ObjectHandle kept = SpawnVolume<FoliageVolume>(world);
    auto level = world.CreateLevel("Forest");
    REQUIRE(level);
    REQUIRE(world.SpawnActor<FoliageVolume>(SpawnParams::At(Transform{}, level.Value())));
    REQUIRE(world.SpawnActor<FoliageBlockingVolume>(SpawnParams::At(Transform{}, level.Value())));
    REQUIRE(foliage.Volumes().Size() == 2 && foliage.BlockingVolumes().Size() == 1);
    REQUIRE(world.DestroyLevel(level.Value()) && bench.surface.rig.Tick());
    REQUIRE(foliage.Volumes().Size() == 1 && foliage.BlockingVolumes().IsEmpty());
    CHECK(foliage.Volumes()[0] == kept);
}

// 상자는 100 cm이고 부딪치지 않는다. 땅과 메시에만 심고, 막는 볼륨은 모두 막는다.
TEST(FoliageTools_VolumeDefaults) {
    StrokeBench bench;
    World& world = bench.Current();
    const ObjectHandle volume = SpawnVolume<FoliageVolume>(world);
    const ObjectHandle blocker = SpawnVolume<FoliageBlockingVolume>(world);
    ObjectHandle boxes[2];
    REQUIRE(world.With<FoliageVolume>(volume, [&boxes](const FoliageVolume& value) noexcept {
        boxes[0] = value.BoxHandle();
        CHECK(value.allowTerrain && value.allowStaticMesh && !value.allowTranslucent &&
              !value.allowFoliage && !value.showDebugTiles && value.spawner.IsNull());
    }));
    REQUIRE(world.With<FoliageBlockingVolume>(
        blocker, [&boxes](const FoliageBlockingVolume& value) noexcept {
            boxes[1] = value.BoxHandle();
            CHECK(value.targetVolume.IsNull() && !value.useFalloffCurve);
            // 켜면 가운데를 비우고 가장자리에 남긴다.
            CHECK(value.falloffCurve.Evaluate(0.0f) == 0.0f &&
                  value.falloffCurve.Evaluate(1.0f) == 1.0f);
        }));
    for (const ObjectHandle box : boxes) {
        CHECK(world.With<FoliageVolumeBox>(box, [](const FoliageVolumeBox& value) noexcept {
            CHECK(value.UnscaledBoxExtent() == Vec3d(100.0, 100.0, 100.0));
            CHECK(value.CollisionProfileName() == StringView("NoCollision"));
        }));
    }
}

// 상자가 닿는 타일의 경계를 가운데 높이에 긋는다. 너무 많으면 테두리만 긋는다.
TEST(FoliageTools_VolumeDrawsItsTiles) {
    StrokeBench bench;
    World& world = bench.Current();
    const Transform place(Quatd::Identity(), Vec3d(500.0, -500.0, 40.0), Vec3d(6.0, 2.0, 1.0));
    auto volume = world.SpawnActor<FoliageVolume>(SpawnParams::At(place, world.PersistentLevel()));
    REQUIRE(volume);
    ObjectHandle box;
    REQUIRE(world.With<FoliageVolume>(
        volume.Value(), [&box](const FoliageVolume& value) noexcept { box = value.BoxHandle(); }));
    ShapeLineList lines(FoliageAllocator());
    const auto draw = [&](float tileSize) noexcept {
        lines.Clear();
        CHECK(world.With<FoliageVolumeBox>(box, [&](FoliageVolumeBox& value) noexcept {
            CHECK(value.HasEditorSelectionLines());
            value.ShowTiles(tileSize);
            value.AppendEditorSelectionLines(lines);
        }));
    };
    draw(0.0f);
    CHECK(lines.Lines().IsEmpty());
    // x는 −100에서 1100까지라 타일 셋, y는 −700에서 −300까지라 하나다.
    draw(1000.0f);
    REQUIRE(lines.Lines().Size() == 6);
    for (const ShapeLine& line : lines.Lines()) {
        CHECK(line.start.z == 40.0 && line.end.z == 40.0 && line.color == Color::Yellow());
        for (const Vec3d& point : {line.start, line.end}) {
            CHECK(point.x >= -1000.0 && point.x <= 2000.0);
            CHECK(point.y >= -1000.0 && point.y <= 0.0);
        }
    }

    draw(10.0f);
    CHECK(lines.Lines().Size() == 4);
}

// 볼륨을 지우면 줄이 빈다. 그 변경은 바닥 표를 건드리지 않고, 되돌리고 다시 할 수 있다.
TEST(FoliageTools_VolumeRowsAreChangedAndUndone) {
    StrokeBench bench;
    (void)bench.surface.AddPlate(0.0);
    REQUIRE(bench.PaintOnce(0.0, 0.0) == BrushCount);
    World& world = bench.Current();
    const Array<FoliageInstanceKey> keys = AllKeys(bench);
    const Guid volume{7, 7};
    REQUIRE(OwnAll(world, keys, volume));
    const ObjectHandle cell = keys[0].cell;
    const auto baseRevision = [&]() noexcept {
        uint64 revision = 0;
        CHECK(
            world.With<FoliageCellComponent>(cell, [&](const FoliageCellComponent& value) noexcept {
                revision = value.BasesRevision();
            }));
        return revision;
    };
    const uint64 bases = baseRevision();
    const SoftEntityId none(FoliageAllocator());

    // 취소하면 돌아온다.
    FoliageStrokeEdits edits(world, bench.search);
    REQUIRE(edits.SetVolume(cell, 0, none) && VolumeOf(world, keys[0]) == Guid{});
    CHECK(edits.SetVolume(cell, 9, none).Error() == ErrorCode::InvalidArgument);
    edits.Revert();
    CHECK(VolumeOf(world, keys[0]) == volume);

    // 두 번 바꿔도 처음과 끝만 남는다.
    SoftEntityId other(FoliageAllocator());
    other.entity = Guid{8, 8};
    REQUIRE(edits.SetVolume(cell, 0, other) && edits.SetVolume(cell, 0, none));
    auto committed = edits.Commit(bench.sink);
    REQUIRE(committed && committed.Value());
    const Array<FoliageVolumeChange>& changes = bench.sink.rows.volumes;
    REQUIRE(changes.Size() == 1 && bench.sink.changes.IsEmpty());
    CHECK(bench.sink.rows.bases.IsEmpty());
    CHECK(changes[0].cell == cell && changes[0].volume == 0);
    CHECK(changes[0].before.entity == volume && changes[0].after.IsNull());
    CHECK(ApplyFoliageVolumeChange(world, changes[0], true) && VolumeOf(world, keys[0]) == volume);
    CHECK(ApplyFoliageVolumeChange(world, changes[0], false) && VolumeOf(world, keys[0]) == Guid{});
    CHECK(baseRevision() == bases);

    // 처음과 같아지면 기록할 것이 없다.
    SoftEntityId same(FoliageAllocator());
    same.entity = volume;
    REQUIRE(ApplyFoliageVolumeChange(world, changes[0], true));
    FoliageStrokeEdits again(world, bench.search);
    CHECK(again.SetVolume(cell, 0, none) && again.SetVolume(cell, 0, same));
    auto nothing = again.Commit(bench.sink);
    CHECK(nothing && !nothing.Value());
}

// 볼륨을 지우는 기록에는 빈 줄과 지운 식생이 함께 든다. 되돌리고 다시 해도, 기록하지 못해도 둘은
// 함께 간다.
TEST(FoliageTools_VolumeRowAndItsPlantsGoTogether) {
    StrokeBench bench;
    (void)bench.surface.AddPlate(0.0, 0.0, 3000.0);
    REQUIRE(bench.PaintOnce(1000.0, 1000.0) > 0 && bench.CountCells() == 1);
    World& world = bench.Current();
    const Array<FoliageInstanceKey> keys = AllKeys(bench);
    const Guid volume{7, 7};
    REQUIRE(OwnAll(world, keys, volume));
    const Array<FoliageInstance> before = bench.CopyAll();
    const ObjectHandle cell = keys[0].cell;
    Array<uint32> ids(FoliageAllocator());
    for (const FoliageInstanceKey& key : keys) {
        REQUIRE(key.cell == cell && key.block == keys[0].block && ids.TryPushBack(key.id));
    }

    const SoftEntityId none(FoliageAllocator());
    const auto isWhole = [&]() noexcept {
        return IsSame(bench.CopyAll(), before) && CountOwned(world, keys, volume) == keys.Size();
    };
    const auto remove = [&](FoliageStrokeEdits& edits) noexcept {
        return edits.Remove(cell, keys[0].block, ids.View()) && edits.SetVolume(cell, 0, none);
    };
    {
        FoliageStrokeEdits edits(world, bench.search);
        REQUIRE(remove(edits) && bench.CountAll() == 0);
        bench.sink.canPrepare = false;
        CHECK(edits.Commit(bench.sink).Error() == ErrorCode::OutOfMemory);
        bench.sink.canPrepare = true;
        edits.Revert();
        CHECK(isWhole());
    }

    FoliageStrokeEdits edits(world, bench.search);
    REQUIRE(remove(edits));
    auto committed = edits.Commit(bench.sink);
    REQUIRE(committed && committed.Value());
    REQUIRE(bench.sink.changes.Size() == 1 && bench.sink.rows.volumes.Size() == 1);
    const FoliageVolumeChange& row = bench.sink.rows.volumes[0];
    for (int32 round = 0; round < 2; ++round) {
        CHECK(Replay(world, bench.sink.changes, true) &&
              ApplyFoliageVolumeChange(world, row, true));
        CHECK(isWhole());
        CHECK(Replay(world, bench.sink.changes, false) &&
              ApplyFoliageVolumeChange(world, row, false));
        CHECK(bench.CountAll() == 0);
    }
}

// 정리는 없어진 볼륨의 식생을 손으로 놓은 것으로 바꾸고, 있는 볼륨의 것은 지킨다.
TEST(FoliageTools_CleanupForgetsLostVolumes) {
    StrokeBench bench;
    (void)bench.surface.AddPlate(0.0, 0.0, 3000.0);
    REQUIRE(bench.PaintOnce(1000.0, 1000.0) > 0 && bench.CountCells() == 1);
    World& world = bench.Current();
    const Array<FoliageInstanceKey> keys = AllKeys(bench);
    const ObjectHandle volume = SpawnVolume<FoliageVolume>(world);
    const Guid entity = world.GetEntityId(volume);
    // 앞의 볼륨은 World에 없다. 지키는 줄의 번호가 1에서 0이 된다.
    REQUIRE(OwnAll(world, keys, Guid{7, 7}) && OwnAll(world, keys, entity));
    auto planned = PlanFoliageCleanup(world, bench.sink);
    REQUIRE(planned && planned.Value().swaps.Size() == 1 && planned.Value().removedRows == 1);
    REQUIRE(SwapFoliageCell(world, planned.Value().swaps[0]));
    CHECK(CountOwned(world, keys, entity) == keys.Size() && ValueOf(world, keys[0]).volume == 0);

    REQUIRE(world.DestroyActor(volume) && bench.surface.rig.Tick());
    auto lost = PlanFoliageCleanup(world, bench.sink);
    REQUIRE(lost && lost.Value().swaps.Size() == 1);
    REQUIRE(SwapFoliageCell(world, lost.Value().swaps[0]));
    CHECK(bench.CountAll() == keys.Size());
    for (const FoliageInstanceKey& key : keys) {
        CHECK(ValueOf(world, key).volume == FoliageInstance::NoVolume);
    }

    auto clean = PlanFoliageCleanup(world, bench.sink);
    CHECK(clean && clean.Value().IsEmpty());
}

// 막는 볼륨은 다른 Actor를 가리킨 채 저장되고 열린다. 쿠킹에는 볼륨이 없고 심은 것은 있다.
TEST(FoliageTools_VolumesAreSavedButNotCooked) {
    using namespace rocks::test::foliage_cell_cook;
    CellCookScene scene("foliage-volume");
    REQUIRE(scene.ready && scene.UseGraphics() && scene.Plant(TreeId, 5));
    World& world = *scene.world;
    const auto spawn = [&]<class VolumeType>(VolumeType*) noexcept {
        auto made = world.SpawnActor<VolumeType>(SpawnParams::At(Transform{}, scene.levelHandle));
        CHECK(made);
        return made ? made.Value() : ObjectHandle{};
    };
    const ObjectHandle volume = spawn(static_cast<FoliageVolume*>(nullptr));
    const ObjectHandle blocker = spawn(static_cast<FoliageBlockingVolume*>(nullptr));
    auto ref = world.MakeEntityRef(FoliageAllocator(), volume, scene.levelHandle);
    REQUIRE(ref);
    REQUIRE(world.With<FoliageBlockingVolume>(blocker, [&ref](FoliageBlockingVolume& value) {
        return value.targetVolume.Assign(ref.Value());
    }));
    REQUIRE(world.With<FoliageCellComponent>(
        scene.node, [&ref](FoliageCellComponent& cell) noexcept -> Result<void> {
            SoftEntityId owner(FoliageAllocator());
            if (auto assigned = owner.Assign(ref.Value()); !assigned) {
                return assigned;
            }

            auto row = cell.FindOrAddVolume(owner);
            FoliageInstance plant = cell.Blocks()[0].instances[0];
            plant.volume = row ? row.Value() : plant.volume;
            return cell.SetInstances(0, Span<const FoliageInstance>(&plant, 1));
        }));
    // 쿠킹한 레벨은 없는 볼륨의 스포너를 읽지 않는다.
    REQUIRE(world.With<FoliageVolume>(volume, [](FoliageVolume& value) noexcept {
        return value.spawner.TryAssign(FixedId(ForestId), StringView());
    }));
    const Guid volumeEntity = world.GetEntityId(volume);
    const Guid blockerEntity = world.GetEntityId(blocker);
    REQUIRE(scene.SaveLevelPackage());

    MemoryPackageSink sink(scene.env.allocator);
    REQUIRE(scene.CookLevel(sink));
    CHECK(scene.warnings.IsEmpty());
    UniquePtr<ObjectRegistry> registry = MakeLoadRegistry(scene.env, 1);
    LoadedCookedLevel loaded;
    REQUIRE(registry && LoadCooked(scene.env, *registry, sink.Bytes(), loaded));
    // 남는 Actor는 칸과, 새 레벨에 늘 있는 WorldSettings다.
    const LevelAsset* cooked = Pointer<LevelAsset>(*registry, loaded.asset);
    REQUIRE(cooked != nullptr);
    REQUIRE(cooked->actorCount == 2 && cooked->componentData.Size() == 1);
    auto contents = ReadPackage(scene.env.allocator, sink.Bytes(), PackageReadOptions{});
    REQUIRE(contents);
    for (const PackageDependencyEntry& dependency : contents.Value().dependencies) {
        CHECK(!(dependency.asset == FixedId(ForestId)));
    }

    const LevelComponentData& cell = cooked->componentData[0];
    Array<uint8> bytes(scene.env.allocator);
    bool inPackage = false;
    REQUIRE(CookedBulkBytes(scene.env, *registry, loaded, sink.Bytes(), {}, cell.data, cell.codec,
                            cell.rawBytes, bytes, inPackage));
    auto plants = FoliageCookedCellData::TryRead(bytes.View(), 1);
    CHECK(plants && plants.Value()[0].instances.Size() == 5);
    for (const WorldBodyType& type : cooked->bodyTypes) {
        CHECK(type.type != GeneratedType<FoliageVolume>::Id() &&
              type.type != GeneratedType<FoliageBlockingVolume>::Id() &&
              type.type != GeneratedType<FoliageVolumeBox>::Id());
    }

    // 같은 레벨을 다른 World에 연다.
    WorldDesc desc;
    desc.name = "FoliageVolumeOpen";
    desc.kind = WorldKind::Editor;
    desc.context = {0x464f4c564f4cull, 1};
    desc.timeStep = {1.0 / 60.0, 0.25, 8};
    auto made =
        UniquePtr<World>::TryMake(scene.env.allocator, scene.env.allocator, scene.env.types, desc);
    REQUIRE(made && made.Value()->Initialize());
    World& next = *made.Value();
    auto opened = OpenLevel(scene.env.allocator, *scene.set, next, FixedId(LevelId));
    REQUIRE(opened);
    const ObjectHandle openedBlocker = next.FindActorByEntityId(blockerEntity);
    REQUIRE(!openedBlocker.IsNull());
    auto target = Result<EntityRef>::Failure(ErrorCode::NotFound);
    REQUIRE(next.With<FoliageBlockingVolume>(
        openedBlocker, [&target](const FoliageBlockingVolume& value) noexcept {
            target = value.targetVolume.ToRef(FoliageAllocator());
        }));
    REQUIRE(target);
    const ObjectHandle resolved = next.Resolve(target.Value(), opened.Value().level);
    CHECK(!resolved.IsNull() && resolved == next.FindActorByEntityId(volumeEntity));
    CHECK(next.Shutdown());
}

} // namespace rocks::test::foliage_volume_tests_file

#endif
