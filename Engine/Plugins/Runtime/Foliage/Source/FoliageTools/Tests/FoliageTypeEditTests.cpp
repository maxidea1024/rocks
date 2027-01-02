// 놓인 식생의 종류를 고치는 명령과 정리와 틀린 것 찾기의 시험이다(Docs/Design/Foliage 11.5절,
// 11.6절, 11.14절 FL3a2).
#include "FoliageEditTestSupport.h"

#include <Base/Compiler.h>
#include <Base/InitializerList.h>

#if ROCKS_WITH_EDITOR_DATA
#include <FoliageTools/Actors/FoliageActorEdits.h>
#include <FoliageTools/Actors/FoliageActorTraits.h>
#include <FoliageTools/Edit/FoliageCleanup.h>
#include <FoliageTools/Edit/FoliageInvalidSearch.h>
#include <FoliageTools/Edit/FoliageTypeEdits.h>

namespace rocks::test::foliage_type_edit_tests_file {

namespace {

using namespace rocks::test::foliage_edit;

SoftObjectRef<FoliageType> TypeRefOf(uint64 id) noexcept {
    SoftObjectRef<FoliageType> type(FoliageAllocator());
    CHECK(type.TryAssign(asset_test::FixedId(id), StringView()));
    return type;
}

usize CountOf(World& world, uint64 type) noexcept {
    auto count = CountFoliageOfType(world, TypeRefOf(type));
    CHECK(count);
    return count ? count.Value() : 0;
}

// 자리와 회전과 크기가 같은지다. 칸과 번호는 보지 않는다.
bool HaveSamePoses(const Array<FoliageInstance>& left,
                   const Array<FoliageInstance>& right) noexcept {
    if (left.Size() != right.Size()) {
        return false;
    }

    for (usize index = 0; index < left.Size(); ++index) {
        if (left[index].position != right[index].position ||
            left[index].rotation != right[index].rotation ||
            left[index].scale != right[index].scale) {
            return false;
        }
    }

    return true;
}

// 모든 칸에서 type의 식생을 칸과 번호의 차례로 복사한다.
Array<FoliageInstance> CopyOf(StrokeBench& bench, uint64 type) noexcept {
    Array<ObjectHandle> cells(FoliageAllocator());
    Array<FoliageInstance> all(FoliageAllocator());
    CHECK(bench.surface.rig.Foliage().AppendCells(cells));
    const SoftObjectRef<FoliageType> wanted = TypeRefOf(type);
    for (const ObjectHandle cell : cells) {
        CHECK(bench.Current().With<FoliageCellComponent>(
            cell, [&](const FoliageCellComponent& component) noexcept -> Result<void> {
                for (usize block = 0; block < component.Types().Size(); ++block) {
                    if (component.Types()[block] == wanted) {
                        return all.TryAppend(component.Blocks()[block].instances.View());
                    }
                }

                return Result<void>::Success();
            }));
    }

    return all;
}

struct TypeBench : ActorBench {
    Optional<FoliagePaintType> Plant(uint64 id) noexcept {
        FoliageTypeStaticMesh mesh(FoliageAllocator());
        auto paint = FoliagePaintType::Capture(Current(), TypeRefOf(id), mesh);
        CHECK(paint);
        return paint ? Optional<FoliagePaintType>(Move(paint.Value()))
                     : Optional<FoliagePaintType>();
    }

    Optional<FoliagePaintType> Shrub(ClassRef<Actor> actorClass) noexcept {
        FoliageTypeActor shrub(FoliageAllocator());
        shrub.actorClass = actorClass;
        auto paint = FoliagePaintType::CaptureActor(Current(), TypeRefOf(ShrubType), shrub, {});
        CHECK(paint);
        return paint ? Optional<FoliagePaintType>(Move(paint.Value()))
                     : Optional<FoliagePaintType>();
    }

    usize Replace(uint64 from, const FoliagePaintType& to) noexcept {
        auto replaced = ReplaceFoliageType(Current(), TypeRefOf(from), to, bench.sink);
        CHECK(replaced && replaced.Value().refusedByLevel == 0);
        return replaced ? replaced.Value().changed : 0;
    }
};

// 다 볼 때까지 나눠서 찾는다.
Array<FoliageInstanceKey> FindInvalid(World& world, const FoliagePaintType& type,
                                      usize most = 7) noexcept {
    Array<FoliageInstanceKey> found(FoliageAllocator());
    auto search = FoliageInvalidSearch::Begin(world);
    if (!search) {
        platform::Fatal("The foliage search did not start");
    }

    const FoliagePaintType* const types[] = {&type};
    for (;;) {
        const usize before = search.Value().Checked();
        auto done = search.Value().Step(Span<const FoliagePaintType* const>(types), most);
        CHECK(done && search.Value().Checked() - before <= most);
        if (!done || done.Value()) {
            break;
        }
    }

    CHECK(search.Value().Undecided() == 0 && found.TryAppend(search.Value().Found()));
    return found;
}

} // namespace

// 메시와 Actor의 네 조합이다. 자리는 늘 그대로고 되돌리면 돌아온다.
TEST(FoliageTools_ReplaceTypeKeepsPlaces) {
    TypeBench rig;
    const auto heldGrass = HoldType(rig.bench, GrassType);
    const auto heldTree = HoldType(rig.bench, TreeType);
    REQUIRE(rig.PaintOnce() == BrushCount);
    const Array<FoliageInstance> bushes = CopyOf(rig.bench, BushType);
    const auto shrub = rig.Shrub(ClassRef<Actor>::Of<TriggerBox>());
    const auto grass = rig.Plant(GrassType);
    const auto tree = rig.Plant(TreeType);
    const auto bush = rig.Bush();
    REQUIRE(shrub && grass && tree && bush);
    RecordingSink& sink = rig.bench.sink;

    // Actor → 같은 클래스의 Actor: 만들지도 지우지도 않는다.
    CHECK(rig.Replace(BushType, *shrub) == BrushCount && sink.actorSpawns == 1);
    CHECK(sink.actorDestroys == 0 && rig.CountActors() == BrushCount);
    CHECK(HaveSamePoses(CopyOf(rig.bench, ShrubType), bushes));

    // Actor → 메시
    CHECK(rig.Replace(ShrubType, *grass) == BrushCount && rig.CountActors() == 0);
    CHECK(sink.actorSpawns == 1 && sink.actorDestroys == 1);
    CHECK(HaveSamePoses(CopyOf(rig.bench, GrassType), bushes));

    // 메시 → 메시
    CHECK(rig.Replace(GrassType, *tree) == BrushCount);
    CHECK(CountOf(rig.Current(), GrassType) == 0 && CountOf(rig.Current(), TreeType) == BrushCount);
    CHECK(sink.actorSpawns == 1 && sink.actorDestroys == 1);
    CHECK(Replay(rig.Current(), sink.changes, true));
    CHECK(CountOf(rig.Current(), GrassType) == BrushCount && CountOf(rig.Current(), TreeType) == 0);
    CHECK(Replay(rig.Current(), sink.changes, false));

    // 메시 → Actor
    CHECK(rig.Replace(TreeType, *bush) == BrushCount && sink.actorSpawns == 2);
    CHECK(rig.IsWhole() && HaveSamePoses(CopyOf(rig.bench, BushType), bushes));

    CHECK(ReplaceFoliageType(rig.Current(), TypeRefOf(BushType), *bush, sink).Error() ==
          ErrorCode::InvalidArgument);
}

// 타입을 바꿔도 그 식생을 심은 볼륨은 그대로라, 다시 뿌리면 그 식생도 바뀐다.
TEST(FoliageTools_ReplaceTypeKeepsTheVolume) {
    StrokeBench bench;
    (void)bench.surface.AddPlate(0.0);
    REQUIRE(bench.PaintOnce(0.0, 0.0) == BrushCount);
    const Guid volume{7, 7};
    REQUIRE(OwnAll(bench.Current(), AllKeys(bench), volume));
    const auto held = HoldType(bench, TreeType);
    FoliageTypeStaticMesh mesh(FoliageAllocator());
    auto tree = FoliagePaintType::Capture(bench.Current(), TypeRefOf(TreeType), mesh);
    REQUIRE(tree);
    auto replaced =
        ReplaceFoliageType(bench.Current(), TypeRefOf(GrassType), tree.Value(), bench.sink);
    REQUIRE(replaced && replaced.Value().changed == BrushCount);
    const Array<FoliageInstance> trees = CopyOf(bench, TreeType);
    REQUIRE(trees.Size() == BrushCount);
    for (const FoliageInstance& plant : trees) {
        CHECK(plant.volume == 0);
    }

    CHECK(bench.Current().With<FoliageCellComponent>(
        bench.sink.changes[0].cell, [&volume](const FoliageCellComponent& cell) noexcept {
            CHECK(cell.Volumes().Size() == 1 && cell.Volumes()[0].entity == volume);
        }));
}

// 클래스가 다르면 Actor를 새로 만든다. 실패하면 옛 Actor가 그대로다.
TEST(FoliageTools_ReplaceTypeRenewsOtherClasses) {
    TypeBench rig;
    REQUIRE(rig.PaintOnce() == BrushCount);
    const Array<FoliageInstance> before = CopyOf(rig.bench, BushType);
    const auto shrub = rig.Shrub(ClassRef<Actor>::Of<Actor>());
    REQUIRE(shrub);
    rig.bench.sink.canDestroyActors = false;
    CHECK(ReplaceFoliageType(rig.Current(), TypeRefOf(BushType), *shrub, rig.bench.sink).Error() ==
          ErrorCode::OutOfMemory);
    CHECK(rig.IsWhole() && IsSame(CopyOf(rig.bench, BushType), before));
    CHECK(CountOf(rig.Current(), ShrubType) == 0);

    rig.bench.sink.canDestroyActors = true;
    CHECK(rig.Replace(BushType, *shrub) == BrushCount && rig.CountActors() == 0);
    CHECK(rig.bench.sink.actorDestroys == 2);
}

TEST(FoliageTools_RemoveTypeRespectsLevels) {
    TypeBench rig;
    REQUIRE(rig.PaintOnce() == BrushCount);
    const SoftObjectRef<FoliageType> bush = TypeRefOf(BushType);
    const int32 recorded = rig.bench.sink.recorded;
    rig.bench.sink.canEdit = false;
    auto refused = RemoveFoliageType(rig.Current(), bush, rig.bench.sink);
    CHECK(refused && refused.Value().changed == 0 && refused.Value().refusedByLevel == BrushCount);
    CHECK(rig.bench.sink.recorded == recorded && rig.IsWhole());

    rig.bench.sink.canEdit = true;
    auto removed = RemoveFoliageType(rig.Current(), bush, rig.bench.sink);
    CHECK(removed && removed.Value().changed == BrushCount && rig.CountActors() == 0);
    CHECK(rig.bench.CountAll() == 0 && rig.bench.sink.recorded == recorded + 1);
    CHECK(RemoveFoliageType(rig.Current(), SoftObjectRef<FoliageType>(FoliageAllocator()),
                            rig.bench.sink)
              .Error() == ErrorCode::InvalidArgument);
}

// 칠하고, 바꾸고, 정리하고, 다시 칠한다. 세 번 되돌리고 세 번 다시 해도 같다.
TEST(FoliageTools_CleanupSurvivesUndoAndRedo) {
    StrokeBench bench;
    (void)bench.surface.AddPlate(0.0);
    World& world = bench.Current();
    const auto heldGrass = HoldType(bench, GrassType);
    const auto heldTree = HoldType(bench, TreeType);
    REQUIRE(bench.PaintOnce(0.0, 0.0) == BrushCount);
    FoliageTypeStaticMesh source(FoliageAllocator());
    auto tree = FoliagePaintType::Capture(world, TypeRefOf(TreeType), source);
    REQUIRE(tree);
    const Array<FoliageInstance> start = CopyOf(bench, GrassType);
    REQUIRE(ReplaceFoliageType(world, TypeRefOf(GrassType), tree.Value(), bench.sink));
    const Array<FoliageBlockChange> replaced = Move(bench.sink.changes);

    auto planned = PlanFoliageCleanup(world, bench.sink);
    REQUIRE(planned);
    FoliageCleanup& cleanup = planned.Value();
    // 칸마다 풀의 빈 묶음 하나다.
    CHECK(cleanup.swaps.Size() == 4 && cleanup.removedRows == 4 && cleanup.emptyActors.IsEmpty());
    CHECK(cleanup.ByteSize() > BrushCount * sizeof(FoliageInstance));
    const auto swap = [&]() noexcept {
        for (FoliageCellSwap& each : cleanup.swaps) {
            CHECK(SwapFoliageCell(world, each));
        }
    };
    swap();
    auto clean = PlanFoliageCleanup(world, bench.sink);
    CHECK(clean && clean.Value().IsEmpty());
    const Array<FoliageInstance> trees = CopyOf(bench, TreeType);
    REQUIRE(trees.Size() == BrushCount && bench.PaintOnce(0.0, 0.0, 12) > 0);
    const Array<FoliageBlockChange> painted = Move(bench.sink.changes);
    const Array<FoliageInstance> grass = CopyOf(bench, GrassType);

    for (int32 round = 0; round < 3; ++round) {
        CHECK(Replay(world, painted, true));
        CHECK(CountOf(world, GrassType) == 0 && IsSame(CopyOf(bench, TreeType), trees));
        swap();
        CHECK(Replay(world, replaced, true));
        CHECK(IsSame(CopyOf(bench, GrassType), start) && CountOf(world, TreeType) == 0);
        CHECK(bench.surface.rig.Tick());

        CHECK(Replay(world, replaced, false));
        swap();
        CHECK(Replay(world, painted, false));
        CHECK(IsSame(CopyOf(bench, GrassType), grass) && IsSame(CopyOf(bench, TreeType), trees));
        CHECK(bench.surface.rig.Tick());
    }
}

// 프리팹에서 온 칸은 고쳐도 저장되지 않는다. 고치지도, 지우지도, 정리하지도 않는다.
TEST(FoliageTools_PrefabCellsAreLeftAlone) {
    StrokeBench bench;
    (void)bench.surface.AddPlate(0.0, 0.0, 3000.0);
    REQUIRE(bench.PaintOnce(1000.0, 1000.0) > 0 && bench.CountCells() == 1);
    World& world = bench.Current();
    const Array<FoliageInstanceKey> keys = AllKeys(bench);
    const Array<FoliageInstance> before = bench.CopyAll();
    ObjectHandle owner;
    REQUIRE(world.With<FoliageCellComponent>(
        keys[0].cell,
        [&owner](const FoliageCellComponent& cell) noexcept { owner = cell.GetOwner(); }));
    REQUIRE(world.Objects().SetOrigin(world.Access(), owner, ObjectOrigin::PrefabNode));

    FoliageInstanceEdit edit = BeginEdit(bench, keys.View());
    CHECK(edit.Count() == 0 && edit.RefusedByLevel() == keys.Size());
    edit.Cancel();
    auto removed = RemoveFoliageType(world, bench.type, bench.sink);
    CHECK(removed && removed.Value().changed == 0 && removed.Value().refusedByLevel == keys.Size());
    CHECK(IsSame(bench.CopyAll(), before));
    auto planned = PlanFoliageCleanup(world, bench.sink);
    CHECK(planned && planned.Value().IsEmpty());
}

// 식생이 없는 칸은 지울 것이다. 고칠 수 없는 레벨은 보지 않는다.
TEST(FoliageTools_CleanupFindsEmptyCells) {
    StrokeBench bench;
    (void)bench.surface.AddPlate(0.0);
    REQUIRE(bench.PaintOnce(0.0, 0.0) == BrushCount);
    REQUIRE(RemoveFoliageType(bench.Current(), bench.type, bench.sink));
    const usize cells = bench.CountCells();
    auto planned = PlanFoliageCleanup(bench.Current(), bench.sink);
    REQUIRE(planned);
    CHECK(planned.Value().swaps.IsEmpty() && planned.Value().emptyActors.Size() == cells);
    CHECK(cells == 4);
    bench.sink.canEdit = false;
    auto refused = PlanFoliageCleanup(bench.Current(), bench.sink);
    CHECK(refused && refused.Value().IsEmpty());
}

// 바닥에서 5 cm 넘게 떨어지거나, 바닥이 없거나, 바닥이 사라진 식생만 틀린 것이다.
TEST(FoliageTools_InvalidPlantsHaveLostTheirGround) {
    StrokeBench bench;
    const ObjectHandle plate = bench.surface.AddPlate(0.0);
    REQUIRE(bench.PaintOnce(0.0, 0.0) == BrushCount && bench.surface.rig.Tick());
    World& world = bench.Current();
    CHECK(FindInvalid(world, *bench.grass).IsEmpty());

    const Array<FoliageInstanceKey> keys = AllKeys(bench);
    Array<FoliageKeyChange> changes(FoliageAllocator());
    const auto raise = [&](const FoliageInstanceKey& key, double height) noexcept {
        FoliageInstanceEdit edit = BeginEdit(bench, Span<const FoliageInstanceKey>(&key, 1));
        CHECK(edit.Move(Shift(0.0, 0.0, height)) && edit.Finish(changes));
    };
    raise(keys[2], 4.0);
    raise(keys[5], 6.0);
    raise(keys[9], -6.0);
    FoliageInstance loose = ValueOf(world, keys[12]);
    loose.base = FoliageInstance::NoBase;
    REQUIRE(
        world.With<FoliageCellComponent>(keys[12].cell, [&](FoliageCellComponent& cell) noexcept {
            return cell.SetInstances(keys[12].block, Span<const FoliageInstance>(&loose, 1));
        }));
    const Array<FoliageInstanceKey> found = FindInvalid(world, *bench.grass);
    REQUIRE(found.Size() == 3);
    CHECK(found[0] == keys[5] && found[1] == keys[9] && found[2] == keys[12]);

    // 위에 다른 판이 있어도 자기 바닥이 아니면 상관없다.
    (void)bench.surface.AddPlate(3.0);
    CHECK(FindInvalid(world, *bench.grass).Size() == 3);
    REQUIRE(world.DestroyActor(bench.surface.rig.OwnerOf(plate)));
    CHECK(FindInvalid(world, *bench.grass).Size() == keys.Size());

    auto search = FoliageInvalidSearch::Begin(world);
    REQUIRE(search);
    CHECK(search.Value().Step({}, 0).Error() == ErrorCode::InvalidArgument);
    auto none = search.Value().Step({}, 1);
    CHECK(none && none.Value() && search.Value().Checked() == 0);
}

// 바닥을 기억하지 않는 종류는 바닥이 남아 있을 때만 틀린 것이다.
TEST(FoliageTools_DetachedPlantsAreInvalidWithABase) {
    ActorBench rig;
    REQUIRE(rig.PaintOnce() == BrushCount);
    CHECK(FindInvalid(rig.Current(), *rig.Bush()).IsEmpty());
    rig.source.attachToBase = false;
    CHECK(FindInvalid(rig.Current(), *rig.Bush()).Size() == BrushCount);
    REQUIRE(RespawnFoliageActors(rig.Current(), rig.bench.type, FoliageActorTraits::Of(rig.source),
                                 rig.bench.sink));
    CHECK(FindInvalid(rig.Current(), *rig.Bush()).IsEmpty());
}

} // namespace rocks::test::foliage_type_edit_tests_file
#endif
