#include "ShellUnsavedEditsTestSupport.h"

#include <Core/Memory/UniquePtr.h>
#include <EditorBackend/AssetEditing/AssetEditing.h>
#include <EditorBackend/Documents/EditDocuments.h>
#include <EditorBackend/Transactions/TransactionHistory.h>
#include <EditorBackend/Transactions/TransactionScope.h>
#include <EditorFramework/Shell/ShellAppliedEdits.h>

// 적용해야 레벨에 보이는 편집의 시험이다(Docs/Design/MaterialEditor 12.4절): 되돌리기가 적용한 값과
// 저장 상태를 되찾고, 적용·저장이 되돌릴 자리를 옮긴다.
#if ROCKS_WITH_EDITOR_DATA

namespace shell_applied_edits_tests_file {

using namespace rocks;
using namespace rocks::shell_unsaved_edits_test;
using editor::AppliedEditsHold;
using editor::AssetEditing;
using editor::EditDocuments;
using editor::ShellAppliedEdits;
using editor::TransactionScope;

constexpr StringView DiscardTitle = "Discard Changes";

struct AppliedScene {
    AppliedScene() noexcept : documents(rig.env.allocator) {
    }

    bool Prepare() noexcept {
        if (!rig.Prepare()) {
            return false;
        }

        auto made = UniquePtr<AssetEditing>::TryMake(rig.env.allocator, rig.env.allocator,
                                                     rig.Packages(), documents);
        if (!made || !made.Value()->Start()) {
            return false;
        }

        editing = Move(made.Value());
        auto shown = UniquePtr<ShellUnsavedEdits>::TryMake(
            rig.env.allocator, rig.env.allocator, rig.Packages(), platform::PhysicalFileSystem(),
            rig.SavedDirectory(), rig.host);
        if (!shown) {
            return false;
        }

        edits = Move(shown.Value());
        edits->Start();
        auto service = UniquePtr<ShellAppliedEdits>::TryMake(rig.env.allocator, rig.env.allocator,
                                                             *editing, *edits);
        if (!service) {
            return false;
        }

        applied = Move(service.Value());
        return true;
    }

    EditableAsset* Hero() noexcept {
        return Pointer<EditableAsset>(rig.Packages().Registry(),
                                      RepresentativeOf(rig.Packages(), HeroEditId));
    }

    bool SetLevel(int32 level) noexcept {
        TransactionScope scope(editing->History(), "Set Level");
        if (!editing->History().RecordObject(RepresentativeOf(rig.Packages(), HeroEditId))) {
            return false;
        }

        Hero()->level = level;
        return true;
    }

    void Tick() noexcept {
        applied->Tick();
        edits->Tick();
    }

    bool Dirty() noexcept {
        return rig.Packages().Find(FixedId(HeroEditId))->dirty;
    }

    EditsScene rig;
    EditDocuments documents;
    UniquePtr<AssetEditing> editing;
    UniquePtr<ShellUnsavedEdits> edits;
    UniquePtr<ShellAppliedEdits> applied;
};

// 적용하지 않은 변경만 되돌린다. 되돌린 뒤에는 저장 상태도 붙잡은 때와 같고, 실행 취소 하나로 다시
// 돌아온다.
TEST(ShellAppliedEdits_RevertsUnappliedChanges) {
    AppliedScene scene;
    REQUIRE(scene.Prepare());
    const int32 saved = scene.Hero()->level;
    auto held = scene.applied->Hold(FixedId(HeroEditId), FixedId(PreviewEditId), true);
    REQUIRE(held);
    AppliedEditsHold hold = Move(held.Value());
    CHECK(hold.IsActive() && hold.HasPreview() && !hold.HasUnapplied());
    REQUIRE(hold.Revert(DiscardTitle));
    CHECK(scene.editing->History().UndoCount() == 0);

    REQUIRE(scene.SetLevel(saved + 1));
    REQUIRE(scene.SetLevel(saved + 2));
    scene.Tick();
    CHECK(hold.HasUnapplied() && scene.Dirty());
    REQUIRE(hold.Revert(DiscardTitle));
    CHECK(scene.Hero()->level == saved && !scene.Dirty() && !hold.HasUnapplied());
    scene.Tick();
    CHECK(scene.rig.host.useCalls == 0);
    REQUIRE(scene.editing->History().Undo());
    CHECK(scene.Hero()->level == saved + 2 && scene.Dirty() && hold.HasUnapplied());
    // 두 번째 되돌리기도 같은 자리로 간다.
    REQUIRE(hold.Revert(DiscardTitle));
    CHECK(scene.Hero()->level == saved && !scene.Dirty());

    hold.Reset();
    CHECK(!hold.IsActive() && hold.Apply().Error() == ErrorCode::NotReady);
    CHECK(hold.Revert(DiscardTitle).Error() == ErrorCode::NotReady);
}

// 적용하면 되돌릴 자리가 적용한 값이다. 저장하지 않았으므로 되돌려도 dirty다.
TEST(ShellAppliedEdits_ApplyMovesTheAppliedState) {
    AppliedScene scene;
    REQUIRE(scene.Prepare());
    const int32 saved = scene.Hero()->level;
    auto held = scene.applied->Hold(FixedId(HeroEditId), FixedId(PreviewEditId), true);
    REQUIRE(held);
    REQUIRE(scene.SetLevel(saved + 1));
    REQUIRE(held.Value().Apply());
    CHECK(scene.rig.host.useCalls == 1);
    REQUIRE(scene.SetLevel(saved + 2));
    REQUIRE(held.Value().Revert(DiscardTitle));
    CHECK(scene.Hero()->level == saved + 1 && scene.Dirty());
    scene.Tick();
    CHECK(scene.rig.host.useCalls == 1);
}

// 저장은 적용이다. 레벨은 저장된 파일을 읽고, 되돌릴 자리는 저장한 값이다.
TEST(ShellAppliedEdits_SaveCountsAsApply) {
    AppliedScene scene;
    REQUIRE(scene.Prepare());
    const int32 saved = scene.Hero()->level;
    auto held = scene.applied->Hold(FixedId(HeroEditId), FixedId(PreviewEditId), true);
    REQUIRE(held);
    REQUIRE(scene.SetLevel(saved + 1));
    REQUIRE(scene.rig.Save(HeroEditId));
    scene.Tick();
    CHECK(!held.Value().HasUnapplied() && scene.rig.host.PathOf(HeroEditId).IsEmpty());
    REQUIRE(scene.SetLevel(saved + 2));
    REQUIRE(held.Value().Revert(DiscardTitle));
    CHECK(scene.Hero()->level == saved + 1 && !scene.Dirty());
}

} // namespace shell_applied_edits_tests_file

#endif
