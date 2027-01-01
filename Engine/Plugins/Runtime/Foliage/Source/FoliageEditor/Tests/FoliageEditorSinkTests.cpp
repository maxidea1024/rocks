// 획의 되돌리기 시험이다(Docs/Design/Foliage 11.3절, 11.14절 FL3a3): 획 하나가 되돌리기 하나, 새
// 칸과 Actor의 왕복, 도중의 취소, 남기지 않는 획, 일부만 된 되돌리기, 단계의 크기와 handle 바꾸기.
#include "FoliageEditorTestSupport.h"

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA
#include "../Private/Transactions/FoliageChangeStep.h"

#include <EditorBackend/Transactions/ObjectRemapTable.h>
#include <FoliageTools/Cells/FoliageCellLookup.h>

namespace rocks::test::foliage_editor_sink_tests_file {

namespace {

using namespace rocks::test::foliage_editor;

// cell을 가진 칸 Actor다.
ObjectHandle CellActorOf(StrokeBench& bench, ObjectHandle cell) noexcept {
    return bench.surface.rig.OwnerOf(cell);
}

} // namespace

// 여러 번 칠한 획도 되돌리기 하나다. 새로 만든 칸까지 없어지고, 두 번 되풀이해도 같다.
TEST(FoliageEditor_StrokeIsOneUndo) {
    StrokeBench bench;
    (void)bench.surface.AddPlate(0.0, 0.0, 3000.0);
    EditorRig rig(bench);
    REQUIRE(rig.sink.Begin("Paint"));
    {
        FoliageStroke stroke = rig.BeginStroke();
        CHECK(stroke.Paint(*bench.grass, StrokeBench::BrushAt(0.0, 0.0)));
        CHECK(stroke.Paint(*bench.grass, StrokeBench::BrushAt(500.0, 0.0)));
        auto finished = stroke.Finish();
        CHECK(finished && finished.Value());
    }

    rig.sink.End(true);
    CHECK(rig.History().UndoCount() == 1 && !rig.History().IsOpen());
    const Array<FoliageInstance> painted = bench.CopyAll();
    CHECK(painted.Size() == 2 * BrushCount && bench.CountCells() == 4);

    for (int32 round = 0; round < 2; ++round) {
        CHECK(rig.Undo());
        CHECK(bench.CountAll() == 0 && bench.CountCells() == 0);
        CHECK(rig.Redo());
        CHECK(IsSame(bench.CopyAll(), painted) && bench.CountCells() == 4);
    }

    // 이미 있는 칸에 더한 획은 더한 것만 되돌린다.
    CHECK(rig.Paint(*bench.grass, 1000.0, 1000.0, 9) > 0);
    CHECK(rig.History().UndoCount() == 2 && rig.Undo());
    CHECK(IsSame(bench.CopyAll(), painted) && rig.Undo() && bench.CountAll() == 0);
}

// Actor를 놓는 종류는 Actor까지 왕복한다.
TEST(FoliageEditor_ActorStrokeIsOneUndo) {
    ActorBench actors;
    EditorRig rig(actors.bench);
    const Optional<FoliagePaintType> bush = actors.Bush();
    const usize placed = rig.Paint(*bush, 0.0, 0.0);
    CHECK(placed > 0 && actors.CountActors() == placed && actors.IsWhole());
    const Array<FoliageInstance> painted = actors.bench.CopyAll();
    CHECK(rig.History().UndoCount() == 1);
    for (int32 round = 0; round < 2; ++round) {
        CHECK(rig.Undo());
        CHECK(actors.CountActors() == 0 && actors.CountActors(true) == 0);
        CHECK(actors.bench.CountAll() == 0 && actors.bench.CountCells() == 0);
        CHECK(rig.Redo());
        CHECK(IsSame(actors.bench.CopyAll(), painted) && actors.IsWhole());
    }

    // 지운 Actor도 돌아온다.
    REQUIRE(rig.sink.Begin("Erase"));
    {
        FoliageStroke stroke = rig.BeginStroke();
        CHECK(stroke.Erase(*bush, StrokeBench::BrushAt(0.0, 0.0)) && stroke.Finish());
    }

    rig.sink.End(true);
    CHECK(actors.bench.surface.rig.Tick() && actors.CountActors() == 0);
    CHECK(rig.Undo() && actors.CountActors() == placed && actors.IsWhole());
    CHECK(rig.Redo() && actors.CountActors() == 0);
}

// 획이 열린 동안 다른 곳은 Transaction을 닫지 못한다. 취소한 획은 만든 칸도 남기지 않는다.
TEST(FoliageEditor_OpenStrokeKeepsItsTransaction) {
    StrokeBench bench;
    (void)bench.surface.AddPlate(0.0);
    EditorRig rig(bench);
    {
        editor::TransactionScope other(rig.History(), "Other");
        CHECK(rig.sink.Begin("Paint").Error() == ErrorCode::Busy && !rig.sink.IsOpen());
    }

    REQUIRE(rig.sink.Begin("Paint"));
    CHECK(rig.sink.Begin("Again").Error() == ErrorCode::Busy);
    const uint64 id = rig.History().OpenId();
    {
        FoliageStroke stroke = rig.BeginStroke();
        CHECK(stroke.Paint(*bench.grass, StrokeBench::BrushAt(0.0, 0.0)));
        CHECK(rig.History().Cancel(id).Error() == ErrorCode::Busy);
        CHECK(rig.History().End(id).Error() == ErrorCode::Busy);
        CHECK(!rig.History().Undo());
        CHECK(stroke.Paint(*bench.grass, StrokeBench::BrushAt(60.0, 0.0)));
        stroke.Cancel();
    }

    CHECK(bench.CountCells() == 4);
    rig.sink.End(false);
    CHECK(!rig.sink.IsOpen() && !rig.History().IsOpen() && rig.History().UndoCount() == 0);
    CHECK(bench.CountAll() == 0 && bench.CountCells() == 0);
    // 붙잡기를 놓았으므로 다음 획이 열린다.
    CHECK(rig.Paint(*bench.grass, 0.0, 0.0) == BrushCount);
}

// 남의 Transaction에 든 획은 그것을 닫지 않는다. 실패하면 만든 칸만 지운다.
TEST(FoliageEditor_JoinedStrokeLeavesTheTransactionOpen) {
    StrokeBench bench;
    (void)bench.surface.AddPlate(0.0);
    EditorRig rig(bench);
    CHECK(rig.sink.Join().Error() == ErrorCode::NotFound && !rig.sink.IsOpen());
    {
        editor::TransactionScope other(rig.History(), "Other");
        REQUIRE(rig.sink.Join());
        CHECK(rig.sink.Join().Error() == ErrorCode::Busy);
        {
            FoliageStroke stroke = rig.BeginStroke();
            CHECK(stroke.Paint(*bench.grass, StrokeBench::BrushAt(0.0, 0.0)));
            CHECK(bench.CountCells() == 4);
            stroke.Cancel();
        }

        rig.sink.End(false);
        CHECK(!rig.sink.IsOpen() && rig.History().IsOpen());
        CHECK(bench.CountAll() == 0 && bench.CountCells() == 0);

        REQUIRE(rig.sink.Join());
        {
            FoliageStroke stroke = rig.BeginStroke();
            CHECK(stroke.Paint(*bench.grass, StrokeBench::BrushAt(0.0, 0.0)) && stroke.Finish());
        }

        rig.sink.End(true);
        CHECK(rig.History().IsOpen());
    }

    CHECK(!rig.History().IsOpen() && rig.History().UndoCount() == 1);
    CHECK(bench.CountAll() == BrushCount && rig.Undo());
    CHECK(bench.CountAll() == 0 && bench.CountCells() == 0);
}

// 놓았다가 모두 지운 획은 바뀐 것이 없다. 칸도 되돌리기도 남지 않는다.
TEST(FoliageEditor_EmptyStrokeLeavesNothing) {
    StrokeBench bench;
    (void)bench.surface.AddPlate(0.0);
    EditorRig rig(bench);
    REQUIRE(rig.sink.Begin("Paint"));
    {
        FoliageStroke stroke = rig.BeginStroke();
        CHECK(stroke.Paint(*bench.grass, StrokeBench::BrushAt(0.0, 0.0)));
        CHECK(stroke.Erase(*bench.grass, StrokeBench::BrushAt(0.0, 0.0)));
        auto finished = stroke.Finish();
        CHECK(finished && !finished.Value());
        rig.sink.End(finished && finished.Value());
    }

    CHECK(bench.CountCells() == 0 && rig.History().UndoCount() == 0);
}

// 읽기 전용 레벨과 닫힌 sink는 아무것도 바꾸지 않는다.
TEST(FoliageEditor_SinkRefusesReadOnlyLevels) {
    StrokeBench bench;
    (void)bench.surface.AddPlate(0.0);
    EditorRig rig(bench);
    World& world = bench.Current();
    CHECK(rig.sink.CheckRecording().Error() == ErrorCode::NotFound);
    {
        FoliageStroke stroke = rig.BeginStroke();
        CHECK(stroke.Paint(*bench.grass, StrokeBench::BrushAt(0.0, 0.0)).Error() ==
              ErrorCode::NotFound);
    }

    rig.sink.SetLevelEditable(false);
    REQUIRE(rig.sink.Begin("Paint"));
    CHECK(!rig.sink.CanEdit(world, world.PersistentLevel()));
    {
        FoliageStroke stroke = rig.BeginStroke();
        auto painted = stroke.Paint(*bench.grass, StrokeBench::BrushAt(0.0, 0.0));
        CHECK(painted && painted.Value().added == 0);
    }

    rig.sink.End(false);
    CHECK(bench.CountCells() == 0 && rig.History().UndoCount() == 0);
    rig.sink.SetLevelEditable(true);
    CHECK(rig.sink.CanEdit(world, world.PersistentLevel()) && !rig.sink.CanEdit(world, {}));
}

// 준비한 뒤에 실패하면 남기라고 해도 취소한다. 잡아 둔 자리도 놓는다.
TEST(FoliageEditor_DiscardedEditIsCanceled) {
    StrokeBench bench;
    (void)bench.surface.AddPlate(0.0);
    EditorRig rig(bench);
    REQUIRE(rig.sink.Begin("Paint"));
    FoliageCellKey key;
    key.level = bench.Current().PersistentLevel();
    key.gridSize = FoliageSettings::DefaultGridSize;
    auto cell = rig.sink.SpawnCell(bench.Current(), key);
    REQUIRE(cell);
    REQUIRE(rig.sink.Prepare(bench.Current(), Array<FoliageBlockChange>(FoliageAllocator()),
                             FoliageRowChanges{}));
    rig.sink.Discard(bench.Current(), {});
    rig.sink.End(true);
    CHECK(rig.History().UndoCount() == 0 && bench.CountCells() == 0);
    CHECK(rig.Paint(*bench.grass, 0.0, 0.0) == BrushCount && rig.Undo());
}

// 칸 하나가 기록 밖에서 없어졌으면 그 칸만 못 옮기고 알린다.
TEST(FoliageEditor_PartialUndoIsReported) {
    StrokeBench bench;
    (void)bench.surface.AddPlate(0.0);
    EditorRig rig(bench);
    REQUIRE(rig.Paint(*bench.grass, 0.0, 0.0) == BrushCount && bench.CountCells() == 4);
    const Array<FoliageInstanceKey> keys = AllKeys(bench);
    Array<FoliageKeyChange> changes(FoliageAllocator());
    REQUIRE(rig.sink.Begin("Move"));
    {
        auto edit = FoliageInstanceEdit::Begin(rig.Current(), rig.sink, keys.View());
        REQUIRE(edit && edit.Value().Move(Shift(0.0, 0.0, 50.0)));
        auto finished = edit.Value().Finish(changes);
        CHECK(finished && finished.Value() && changes.IsEmpty());
    }

    rig.sink.End(true);
    const ObjectHandle lost = keys[0].cell;
    REQUIRE(rig.Current().DestroyActor(CellActorOf(bench, lost)) && bench.surface.rig.Tick());
    auto undone = rig.History().Undo();
    REQUIRE(undone);
    CHECK(undone.Value().structuralFailed == 1 &&
          undone.Value().structuralError != ErrorCode::None);
    usize left = 0;
    for (const FoliageInstanceKey& key : keys) {
        if (key.cell != lost) {
            CHECK(math::Abs(PlaceOf(rig.Current(), key).z) < Tolerance);
            ++left;
        }
    }

    CHECK(left > 0 && bench.CountAll() == left);
}

// 기록의 크기는 바뀐 식생의 수에 비례한다. 칸에 놓인 수와 상관없다.
TEST(FoliageEditor_RecordGrowsWithTheChange) {
    StrokeBench bench;
    (void)bench.surface.AddPlate(0.0);
    REQUIRE(bench.PaintOnce(0.0, 0.0) == BrushCount);
    auto painted =
        FoliageChangeStep::Make(bench.Current(), Move(bench.sink.changes), Move(bench.sink.rows));
    REQUIRE(painted);
    CHECK(painted.Value()->SnapshotBytes() == BrushCount * sizeof(FoliageInstance));
    CHECK(painted.Value()->BoxCount() == 1 && !painted.Value()->TouchesObjects());

    const Array<FoliageInstanceKey> keys = AllKeys(bench);
    Array<FoliageKeyChange> changes(FoliageAllocator());
    FoliageInstanceEdit edit = BeginEdit(bench, Span<const FoliageInstanceKey>(&keys[0], 1));
    REQUIRE(edit.Move(Shift(0.0, 0.0, 5.0)) && edit.Finish(changes));
    auto moved =
        FoliageChangeStep::Make(bench.Current(), Move(bench.sink.changes), Move(bench.sink.rows));
    REQUIRE(moved);
    CHECK(moved.Value()->SnapshotBytes() == 2 * sizeof(FoliageInstance));

    // 같은 방향을 다시 불러도 한 번만 옮긴다.
    Array<ObjectHandle> none(FoliageAllocator());
    CHECK(moved.Value()->Apply(true) && moved.Value()->AppendChanged(none, none) == 1);
    CHECK(moved.Value()->Apply(true) && moved.Value()->AppendChanged(none, none) == 0);
    CHECK(math::Abs(PlaceOf(bench.Current(), keys[0]).z) < Tolerance && none.IsEmpty());
}

// 바닥의 줄도 단계에 든다. 되돌리고 다시 해도 번호는 그대로이고, 끝난 칸의 줄은 빠진다.
TEST(FoliageEditor_BaseRowsAreRecorded) {
    StrokeBench bench;
    (void)bench.surface.AddPlate(0.0);
    REQUIRE(bench.PaintOnce(0.0, 0.0) == BrushCount);
    World& world = bench.Current();
    const ObjectHandle cell = bench.sink.changes[0].cell;
    FoliageBaseRef rock(FoliageAllocator());
    rock.component.entity = Guid{7, 7};
    REQUIRE(rock.component.subPath.TryAssign("mesh"));
    FoliageRowChanges rows;
    REQUIRE(rows.bases.TryEmplaceBack());
    FoliageBaseChange& row = rows.bases[0];
    row.cell = cell;
    REQUIRE(rock.CopyTo(row.before));
    rock.worldTransform.translation = Vec3d(10.0, 0.0, 0.0);
    REQUIRE(rock.CopyTo(row.after));
    uint32 number = 0;
    REQUIRE(world.With<FoliageCellComponent>(cell, [&](FoliageCellComponent& value) noexcept {
        auto added = value.FindOrAddBase(rock);
        CHECK(added);
        number = added ? added.Value() : 0;
    }));
    row.base = number;

    auto step =
        FoliageChangeStep::Make(world, Array<FoliageBlockChange>(FoliageAllocator()), Move(rows));
    REQUIRE(step);
    const usize bytes = step.Value()->SnapshotBytes();
    CHECK(bytes == 2 * (sizeof(FoliageBaseRef) + StringView("mesh").ByteCount()));
    const auto placeOf = [&]() noexcept {
        double x = 0.0;
        CHECK(
            world.With<FoliageCellComponent>(cell, [&](const FoliageCellComponent& value) noexcept {
                x = value.Bases()[number].worldTransform.translation.x;
            }));
        return x;
    };
    CHECK(placeOf() == 10.0);
    CHECK(step.Value()->Apply(true) && placeOf() == 0.0);
    CHECK(step.Value()->Apply(false) && placeOf() == 10.0);

    editor::ObjectRemapInput input;
    input.ended = Span<const ObjectHandle>(&cell, 1);
    editor::ObjectRemapTable table(FoliageAllocator());
    REQUIRE(table.Build(input));
    auto remapped = step.Value()->RemapObjects(table);
    CHECK(remapped && remapped.Value() && step.Value()->SnapshotBytes() == 0);
}

// 볼륨의 줄도 단계에 든다. 끝난 칸의 줄은 빠진다.
TEST(FoliageEditor_VolumeRowsAreRecorded) {
    StrokeBench bench;
    (void)bench.surface.AddPlate(0.0);
    REQUIRE(bench.PaintOnce(0.0, 0.0) == BrushCount);
    World& world = bench.Current();
    const Array<FoliageInstanceKey> keys = AllKeys(bench);
    const Guid volume{7, 7};
    REQUIRE(OwnAll(world, keys, volume));
    FoliageRowChanges rows;
    REQUIRE(rows.volumes.TryEmplaceBack());
    FoliageVolumeChange& row = rows.volumes[0];
    row.cell = keys[0].cell;
    row.volume = ValueOf(world, keys[0]).volume;
    row.before.entity = volume;
    REQUIRE(row.before.subPath.TryAssign("box"));
    REQUIRE(ApplyFoliageVolumeChange(world, row, false) && VolumeOf(world, keys[0]) == Guid{});

    auto step =
        FoliageChangeStep::Make(world, Array<FoliageBlockChange>(FoliageAllocator()), Move(rows));
    REQUIRE(step);
    CHECK(step.Value()->SnapshotBytes() ==
          2 * sizeof(SoftEntityId) + StringView("box").ByteCount());
    CHECK(step.Value()->Apply(true) && VolumeOf(world, keys[0]) == volume);
    CHECK(step.Value()->Apply(false) && VolumeOf(world, keys[0]) == Guid{});

    editor::ObjectRemapInput input;
    input.ended = Span<const ObjectHandle>(&keys[0].cell, 1);
    editor::ObjectRemapTable table(FoliageAllocator());
    REQUIRE(table.Build(input));
    auto remapped = step.Value()->RemapObjects(table);
    CHECK(remapped && remapped.Value() && step.Value()->SnapshotBytes() == 0);
}

// 스크립트를 다시 읽으면 칸의 handle이 바뀐다. 끝난 칸의 것은 빼고, Level이 끝났으면 단계가 끝난다.
TEST(FoliageEditor_ChangeStepFollowsReloadedCells) {
    StrokeBench bench;
    (void)bench.surface.AddPlate(0.0);
    REQUIRE(bench.PaintOnce(0.0, 0.0) == BrushCount && bench.sink.changes.Size() == 4);
    World& world = bench.Current();
    const ObjectHandle first = bench.sink.changes[0].cell;
    const ObjectHandle second = bench.sink.changes[1].cell;
    const usize lost = bench.sink.changes[1].after.Size() * sizeof(FoliageInstance);
    auto step = FoliageChangeStep::Make(world, Move(bench.sink.changes), Move(bench.sink.rows));
    REQUIRE(step);
    const usize bytes = step.Value()->SnapshotBytes();

    editor::ObjectRemapTable empty(FoliageAllocator());
    auto same = step.Value()->RemapObjects(empty);
    CHECK(same && !same.Value());

    // 표는 handle만 보므로 새 handle은 다른 객체의 것이면 된다.
    const ObjectReplacement pairs[] = {{first, CellActorOf(bench, first)}};
    editor::ObjectRemapInput input;
    input.pairs = Span<const ObjectReplacement>(pairs);
    input.ended = Span<const ObjectHandle>(&second, 1);
    editor::ObjectRemapTable table(FoliageAllocator());
    REQUIRE(table.Build(input));
    auto remapped = step.Value()->RemapObjects(table);
    CHECK(remapped && remapped.Value() && step.Value()->SnapshotBytes() == bytes - lost);

    const ObjectHandle level = world.PersistentLevel();
    editor::ObjectRemapInput closing;
    closing.ended = Span<const ObjectHandle>(&level, 1);
    editor::ObjectRemapTable closed(FoliageAllocator());
    REQUIRE(closed.Build(closing));
    CHECK(step.Value()->RemapObjects(closed).Error() == ErrorCode::Destroyed);
    CHECK(step.Value()->SnapshotBytes() == bytes - lost);
}

} // namespace rocks::test::foliage_editor_sink_tests_file
#endif
