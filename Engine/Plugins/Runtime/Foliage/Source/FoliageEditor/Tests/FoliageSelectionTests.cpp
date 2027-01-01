// 고른 식생의 시험이다(Docs/Design/Foliage 11.4절, 11.14절 FL3a3): 집합의 셈, 되돌리기를 따르는
// 고른 것, 바뀐 번호, 다시 읽은 뒤의 handle.
#include "FoliageEditorTestSupport.h"

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA
#include <EditorBackend/Transactions/ObjectRemapTable.h>

namespace rocks::test::foliage_selection_tests_file {

namespace {

using namespace rocks::test::foliage_editor;

FoliageSelection SelectionOf(Span<const FoliageInstanceKey> keys) noexcept {
    auto made = FoliageSelection::Make(keys);
    CHECK(made);
    return made ? Move(made.Value()) : FoliageSelection();
}

FoliageSelection Combined(const FoliageSelection& selection, Span<const FoliageInstanceKey> keys,
                          FoliageSelectionChange change) noexcept {
    auto made = selection.Combine(keys, change);
    CHECK(made);
    return made ? Move(made.Value()) : FoliageSelection();
}

} // namespace

TEST(FoliageEditor_SelectionCombines) {
    StrokeBench bench;
    (void)bench.surface.AddPlate(0.0);
    REQUIRE(bench.PaintOnce(0.0, 0.0) == BrushCount);
    const Array<FoliageInstanceKey> all = AllKeys(bench);
    const FoliageInstanceKey mixed[] = {all[4], all[1], all[4], all[2]};
    const FoliageSelection first = SelectionOf(Span<const FoliageInstanceKey>(mixed));
    CHECK(first.Count() == 3 && first.Contains(all[1]) && first.Contains(all[4]));
    CHECK(!first.Contains(all[0]) && !FoliageSelection().Contains(all[0]));

    const FoliageInstanceKey other[] = {all[2], all[7]};
    const Span<const FoliageInstanceKey> keys(other);
    const FoliageSelection added = Combined(first, keys, FoliageSelectionChange::Add);
    CHECK(added.Count() == 4 && added.Contains(all[7]) && first.Count() == 3);
    const FoliageSelection removed = Combined(first, keys, FoliageSelectionChange::Remove);
    CHECK(removed.Count() == 2 && !removed.Contains(all[2]) && !removed.Contains(all[7]));
    const FoliageSelection toggled = Combined(first, keys, FoliageSelectionChange::Toggle);
    CHECK(toggled.Count() == 3 && !toggled.Contains(all[2]) && toggled.Contains(all[7]));
    const FoliageSelection replaced = Combined(first, keys, FoliageSelectionChange::Replace);
    CHECK(replaced == SelectionOf(keys) && !(replaced == first) && !(replaced == added));
    CHECK(Combined(first, first.Keys(), FoliageSelectionChange::Remove) == FoliageSelection());
    CHECK(Combined(first, {}, FoliageSelectionChange::Add) == first);

    // 없는 번호는 갖고 있지만 고칠 것에는 들지 않는다.
    FoliageInstanceKey missing = all[0];
    missing.id = 0x7fffffff;
    FoliageInstanceKey noBlock = all[0];
    noBlock.block = 99;
    FoliageInstanceKey noCell = all[0];
    noCell.cell = ObjectHandle{};
    const FoliageInstanceKey gone[] = {missing, noBlock, noCell};
    const FoliageSelection partly =
        Combined(first, Span<const FoliageInstanceKey>(gone), FoliageSelectionChange::Add);
    Array<FoliageInstanceKey> present(FoliageAllocator());
    CHECK(partly.Count() == 6 && partly.AppendPresent(bench.Current(), present));
    CHECK(SelectionOf(present.View()) == first);

    // 고르지 않은 식생의 변경은 지나간다.
    FoliageKeyChange renamed;
    renamed.before = all[1];
    renamed.after = all[9];
    FoliageKeyChange unrelated;
    unrelated.before = all[11];
    unrelated.after = all[12];
    const FoliageKeyChange changes[] = {renamed, unrelated};
    auto after = first.Renamed(Span<const FoliageKeyChange>(changes));
    REQUIRE(after);
    CHECK(after.Value().Count() == 3 && after.Value().Contains(all[9]) &&
          !after.Value().Contains(all[1]) && !after.Value().Contains(all[12]));
}

// 고르기도 되돌리기 하나다. 칸을 넘겨 옮긴 식생은 새 번호로 고른 채고, 되돌리면 옛 번호다.
TEST(FoliageEditor_SelectionFollowsUndo) {
    StrokeBench bench;
    (void)bench.surface.AddPlate(0.0, 0.0, 3000.0);
    EditorRig rig(bench);
    REQUIRE(rig.Paint(*bench.grass, 1000.0, 1000.0) > 3);
    const Array<FoliageInstanceKey> all = AllKeys(bench);
    const FoliageSelection chosen = SelectionOf(Span<const FoliageInstanceKey>(all.Data(), 3));
    {
        editor::TransactionScope scope(rig.History(), "Select Foliage");
        CHECK(FoliageSelectionStep::Change(rig.History(), rig.selection, chosen));
        // 같은 것을 다시 골라도 기록하지 않는다.
        CHECK(FoliageSelectionStep::Change(rig.History(), rig.selection, chosen));
    }

    CHECK(rig.selection->current == chosen && rig.selection->revision == 1);
    CHECK(rig.History().UndoCount() == 2);

    Array<FoliageKeyChange> changes(FoliageAllocator());
    REQUIRE(rig.sink.Begin("Move Foliage"));
    {
        auto edit = FoliageInstanceEdit::Begin(rig.Current(), rig.sink, chosen.Keys());
        REQUIRE(edit && edit.Value().Move(Shift(-2000.0, 0.0, 0.0)));
        auto finished = edit.Value().Finish(changes);
        REQUIRE(finished && finished.Value() && changes.Size() == 3);
        auto renamed = chosen.Renamed(changes.View());
        REQUIRE(renamed);
        CHECK(FoliageSelectionStep::Change(rig.History(), rig.selection, Move(renamed.Value())));
    }

    rig.sink.End(true);
    const FoliageSelection moved = rig.selection->current;
    CHECK(moved.Count() == 3 && !(moved == chosen) && rig.History().UndoCount() == 3);
    const auto countPresent = [&]() noexcept {
        Array<FoliageInstanceKey> present(FoliageAllocator());
        CHECK(rig.selection->current.AppendPresent(rig.Current(), present));
        return present.Size();
    };
    CHECK(countPresent() == 3);

    for (int32 round = 0; round < 2; ++round) {
        const uint64 revision = rig.selection->revision;
        CHECK(rig.Undo() && rig.selection->current == chosen && countPresent() == 3);
        CHECK(rig.selection->revision > revision);
        CHECK(rig.Undo() && rig.selection->current.IsEmpty());
        CHECK(rig.Redo() && rig.selection->current == chosen);
        CHECK(rig.Redo() && rig.selection->current == moved && countPresent() == 3);
    }

    // 고른 채로 칠하기를 되돌리면 식생은 없지만 고른 것은 남는다. 다시 하면 그대로 골라져 있다.
    CHECK(rig.Undo() && rig.Undo());
    rig.selection->current = chosen;
    CHECK(rig.Undo() && countPresent() == 0 && rig.selection->current == chosen);
    CHECK(rig.Redo() && countPresent() == 3);
}

// 열린 Transaction이 없으면 고르지 않는다.
TEST(FoliageEditor_SelectionNeedsATransaction) {
    StrokeBench bench;
    (void)bench.surface.AddPlate(0.0);
    EditorRig rig(bench);
    REQUIRE(rig.Paint(*bench.grass, 0.0, 0.0) == BrushCount);
    const Array<FoliageInstanceKey> all = AllKeys(bench);
    CHECK(!FoliageSelectionStep::Change(rig.History(), rig.selection, SelectionOf(all.View())));
    CHECK(rig.selection->current.IsEmpty() && rig.selection->revision == 0);
}

// 다시 읽은 칸의 식생은 새 handle로 골라져 있고, 끝난 칸의 것은 빠진다.
TEST(FoliageEditor_SelectionStepFollowsReloadedCells) {
    StrokeBench bench;
    (void)bench.surface.AddPlate(0.0);
    REQUIRE(bench.PaintOnce(0.0, 0.0) == BrushCount);
    const Array<FoliageInstanceKey> all = AllKeys(bench);
    const FoliageInstanceKey kept = all[0];
    const FoliageInstanceKey ended = all[all.Size() - 1];
    REQUIRE(kept.cell != ended.cell);
    const FoliageInstanceKey both[] = {kept, ended};
    auto state = SharedPtr<FoliageSelectionState>::TryMake(FoliageAllocator());
    REQUIRE(state);
    state.Value()->current = SelectionOf(Span<const FoliageInstanceKey>(both));
    FoliageSelectionStep step(state.Value(), FoliageSelection(), state.Value()->current);
    CHECK(step.SnapshotBytes() == 2 * sizeof(FoliageInstanceKey) && !step.ChangesContent());

    const ObjectHandle fresh = bench.surface.rig.OwnerOf(kept.cell);
    const ObjectReplacement pairs[] = {{kept.cell, fresh}};
    editor::ObjectRemapInput input;
    input.pairs = Span<const ObjectReplacement>(pairs);
    input.ended = Span<const ObjectHandle>(&ended.cell, 1);
    editor::ObjectRemapTable table(FoliageAllocator());
    REQUIRE(table.Build(input));
    auto remapped = step.RemapObjects(table);
    CHECK(remapped && remapped.Value() && step.SnapshotBytes() == sizeof(FoliageInstanceKey));
    CHECK(step.Apply(true) && state.Value()->current.IsEmpty());
    CHECK(step.Apply(false) && state.Value()->current.Count() == 1);
    FoliageInstanceKey expected = kept;
    expected.cell = fresh;
    CHECK(state.Value()->current.Contains(expected));
}

} // namespace rocks::test::foliage_selection_tests_file
#endif
