// 식생 정리의 되돌리기 시험이다(Docs/Design/Foliage 11.6절, 11.14절 FL3a3).
#include "FoliageEditorTestSupport.h"

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA
#include "../Private/Transactions/FoliageCleanupRun.h"

#include <FoliageTools/Edit/FoliageTypeEdits.h>

namespace rocks::test::foliage_cleanup_run_tests_file {

namespace {

using namespace rocks::test::foliage_editor;

Result<void> CleanUp(EditorRig& rig) noexcept {
    auto planned = PlanFoliageCleanup(rig.Current(), rig.sink);
    if (!planned) {
        return Result<void>::Failure(planned.Error());
    }

    return RunFoliageCleanup(rig.History(), rig.Current(), rig.selection, "Clean Up Foliage",
                             Move(planned.Value()));
}

// 할 것이 남았는지다.
bool HasCleanup(EditorRig& rig) noexcept {
    auto planned = PlanFoliageCleanup(rig.Current(), rig.sink);
    CHECK(planned);
    return planned && !planned.Value().IsEmpty();
}

} // namespace

// 칠하고, 종류를 바꾸고, 정리하고, 다시 칠한다. 끝까지 되돌리고 다시 해도 같다.
TEST(FoliageEditor_CleanupIsOneUndo) {
    StrokeBench bench;
    (void)bench.surface.AddPlate(0.0);
    EditorRig rig(bench);
    const auto heldGrass = HoldType(bench, GrassType);
    const auto heldTree = HoldType(bench, TreeType);
    REQUIRE(rig.Paint(*bench.grass, 0.0, 0.0) == BrushCount);
    const Array<FoliageInstance> grass = bench.CopyAll();
    const Array<FoliageInstanceKey> keys = AllKeys(bench);

    SoftObjectRef<FoliageType> treeType(FoliageAllocator());
    REQUIRE(treeType.TryAssign(asset_test::FixedId(TreeType), StringView()));
    FoliageTypeStaticMesh source(FoliageAllocator());
    auto tree = FoliagePaintType::Capture(rig.Current(), treeType, source);
    REQUIRE(tree && rig.sink.Begin("Replace"));
    CHECK(ReplaceFoliageType(rig.Current(), bench.type, tree.Value(), rig.sink));
    auto selected = FoliageSelection::Make(keys.View());
    REQUIRE(selected);
    CHECK(FoliageSelectionStep::Change(rig.History(), rig.selection, Move(selected.Value())));
    rig.sink.End(true);
    CHECK(rig.History().UndoCount() == 2 && HasCleanup(rig));

    CHECK(CleanUp(rig) && bench.surface.rig.Tick());
    CHECK(rig.History().UndoCount() == 3 && !HasCleanup(rig));
    CHECK(rig.selection->current.IsEmpty() && bench.CountAll() == 0);
    CHECK(CleanUp(rig) && rig.History().UndoCount() == 3);

    // 정리한 뒤에 생긴 줄도 되돌리기를 견딘다.
    REQUIRE(rig.Paint(*bench.grass, 0.0, 0.0, 12) > 0);
    const Array<FoliageInstance> later = bench.CopyAll();
    for (int32 round = 0; round < 2; ++round) {
        // 획을 되돌려도 늘어난 줄은 남으므로 정리할 것이 있다.
        CHECK(rig.Undo() && bench.CountAll() == 0 && HasCleanup(rig));
        CHECK(rig.Undo() && HasCleanup(rig) && rig.selection->current.Count() == keys.Size());
        CHECK(rig.Undo() && IsSame(bench.CopyAll(), grass));
        CHECK(rig.Undo() && bench.CountCells() == 0);
        CHECK(rig.Redo() && IsSame(bench.CopyAll(), grass));
        CHECK(rig.Redo() && bench.CountAll() == 0);
        CHECK(rig.Redo() && HasCleanup(rig) && rig.selection->current.IsEmpty());
        CHECK(rig.Redo() && IsSame(bench.CopyAll(), later));
    }
}

// 빈 칸의 Actor는 지우고, 되돌리면 돌아온다. 다른 Transaction 안에서는 하지 않는다.
TEST(FoliageEditor_CleanupRemovesEmptyCells) {
    StrokeBench bench;
    (void)bench.surface.AddPlate(0.0);
    EditorRig rig(bench);
    REQUIRE(rig.Paint(*bench.grass, 0.0, 0.0) == BrushCount && bench.CountCells() == 4);
    REQUIRE(rig.sink.Begin("Remove"));
    CHECK(RemoveFoliageType(rig.Current(), bench.type, rig.sink));
    rig.sink.End(true);

    auto planned = PlanFoliageCleanup(rig.Current(), rig.sink);
    REQUIRE(planned && planned.Value().emptyActors.Size() == 4);
    {
        editor::TransactionScope other(rig.History(), "Other");
        CHECK(RunFoliageCleanup(rig.History(), rig.Current(), rig.selection, "Clean Up Foliage",
                                Move(planned.Value()))
                  .Error() == ErrorCode::Busy);
    }

    CHECK(bench.CountCells() == 4 && CleanUp(rig) && bench.CountCells() == 0);
    CHECK(rig.Undo() && bench.CountCells() == 4);
    CHECK(rig.Undo() && bench.CountAll() == BrushCount);
    CHECK(rig.Redo() && rig.Redo() && bench.CountCells() == 0);
}

} // namespace rocks::test::foliage_cleanup_run_tests_file
#endif
