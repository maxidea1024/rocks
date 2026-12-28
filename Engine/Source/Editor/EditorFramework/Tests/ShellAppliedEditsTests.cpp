#include "ShellAppliedEditsTestSupport.h"

#include <EditorFramework/Shell/AppliedDependencyOpener.h>

#include <Base/Compiler.h>

// 적용해야 레벨에 보이는 편집의 시험이다(Docs/Design/MaterialEditor 12.4절): 되돌리기가 적용한 값과
// 저장 상태를 되찾고, 적용·저장이 되돌릴 자리를 옮긴다.
#if ROCKS_WITH_EDITOR_DATA

namespace shell_applied_edits_tests_file {

using namespace rocks;
using namespace rocks::shell_unsaved_edits_test;
using editor::AppliedDependencyOpener;
using editor::AppliedEditsHold;

constexpr StringView DiscardTitle = "Discard Changes";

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
    REQUIRE(hold.SetUse({.shownOn = FixedId(OtherEditId)}));
    CHECK(scene.rig.host.ShownOn(PreviewEditId) == FixedId(OtherEditId));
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
    CHECK(hold.SetUse({}).Error() == ErrorCode::NotReady);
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

// 미리보기를 두고 적용만 할 수 있다. 되돌릴 자리는 적용한 값이다.
TEST(ShellAppliedEdits_AppliesWithoutTouchingThePreview) {
    AppliedScene scene;
    REQUIRE(scene.Prepare());
    const int32 saved = scene.Hero()->level;
    auto held = scene.applied->Hold(FixedId(HeroEditId), FixedId(PreviewEditId), false);
    REQUIRE(held);
    AppliedEditsHold hold = Move(held.Value());
    REQUIRE(scene.SetLevel(saved + 1));
    const uint32 shown = scene.rig.host.previewCalls;
    REQUIRE(hold.Apply(editor::ApplyPreview::Keep));
    CHECK(scene.rig.host.useCalls == 1 && scene.rig.host.previewCalls == shown);
    CHECK(!hold.HasUnapplied());
    auto updated = hold.UpdatePreview();
    CHECK(updated && updated.Value() && scene.rig.host.previewCalls == shown + 1);
    REQUIRE(scene.SetLevel(saved + 2));
    REQUIRE(hold.Revert(DiscardTitle));
    CHECK(scene.Hero()->level == saved + 1);
    hold.Reset();
    CHECK(hold.UpdatePreview().Error() == ErrorCode::NotReady);
}

// 다른 창은 StampApplied를 견주어 적용하거나 저장한 때를 안다. 고치기만 해서는 바뀌지 않는다.
TEST(ShellAppliedEdits_StampChangesWhenApplied) {
    AppliedScene scene;
    REQUIRE(scene.Prepare());
    const AssetId hero = FixedId(HeroEditId);
    const int32 saved = scene.Hero()->level;
    auto held = scene.applied->Hold(hero, FixedId(PreviewEditId), false);
    REQUIRE(held);
    EditorPackageStamp seen = scene.applied->StampApplied(hero);
    const auto changed = [&scene, &seen, hero]() noexcept {
        const EditorPackageStamp now = scene.applied->StampApplied(hero);
        const bool differs = !SameEditorPackageContent(seen, now);
        seen = now;
        return differs;
    };
    REQUIRE(scene.SetLevel(saved + 1));
    scene.Tick();
    CHECK(!changed());
    REQUIRE(held.Value().Apply(editor::ApplyPreview::Keep));
    CHECK(changed() && !changed());
    REQUIRE(scene.SetLevel(saved + 2));
    CHECK(!changed());
    REQUIRE(held.Value().Revert(DiscardTitle));
    REQUIRE(scene.SetLevel(saved + 3));
    REQUIRE(scene.rig.Save(HeroEditId));
    scene.Tick();
    CHECK(changed() && !changed());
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

// 다른 편집기는 에셋으로 묻는다. 붙잡지 않은 에셋에는 적용할 편집이 없다.
TEST(ShellAppliedEdits_AnswersForTheAsset) {
    AppliedScene scene;
    REQUIRE(scene.Prepare());
    const int32 saved = scene.Hero()->level;
    CHECK(!scene.applied->HasUnapplied(FixedId(HeroEditId)));
    auto held = scene.applied->Hold(FixedId(HeroEditId), FixedId(PreviewEditId), true);
    REQUIRE(held);
    REQUIRE(scene.SetLevel(saved + 1));
    CHECK(scene.applied->HasUnapplied(FixedId(HeroEditId)));
    CHECK(!scene.applied->HasUnapplied(FixedId(OtherEditId)));
    REQUIRE(held.Value().Apply());
    CHECK(!scene.applied->HasUnapplied(FixedId(HeroEditId)));
    REQUIRE(scene.SetLevel(saved + 2));
    held.Value().Reset();
    CHECK(!scene.applied->HasUnapplied(FixedId(HeroEditId)));
    CHECK(scene.applied->WhyUnshown(FixedId(HeroEditId)) == editor::UnshownEditsReason::None);
    REQUIRE(scene.rig.Packages().MarkWriteProtected(FixedId(HeroEditId)));
    CHECK(scene.applied->WhyUnshown(FixedId(HeroEditId)) == editor::UnshownEditsReason::ReadOnly);
}

// 적용한 판은 적용하지 않은 편집이 있을 때만 따로 있고, 적용이나 저장을 따라간다. 편집이 이어져도
// 상태는 그대로다. 되돌리기는 적용한 판을 연 뒤에도 된다.
TEST(ShellAppliedEdits_OpensTheAppliedState) {
    AppliedScene scene;
    REQUIRE(scene.Prepare());
    const AssetId hero = FixedId(HeroEditId);
    const int32 saved = scene.Hero()->level;
    const auto levelOf = [&scene](ObjectHandle package) noexcept {
        ObjectRegistry& registry = scene.rig.Packages().Registry();
        auto object = registry.FindChild(scene.rig.Packages().Access(), package, "");
        const EditableAsset* asset =
            object ? Pointer<EditableAsset>(registry, object.Value()) : nullptr;
        return asset != nullptr && asset->Id() == FixedId(HeroEditId) ? asset->level : -1;
    };
    const auto isNull = [&scene, hero]() noexcept {
        auto opened = scene.applied->OpenApplied(hero);
        return opened && opened.Value().IsNull();
    };
    CHECK(isNull());
    auto held = scene.applied->Hold(hero, FixedId(PreviewEditId), true);
    REQUIRE(held);
    CHECK(isNull());
    const EditorPackageStamp first = scene.applied->StampApplied(hero);

    REQUIRE(scene.SetLevel(saved + 1));
    auto opened = scene.applied->OpenApplied(hero);
    REQUIRE(opened && !opened.Value().IsNull());
    CHECK(levelOf(opened.Value()) == saved && scene.Hero()->level == saved + 1);
    REQUIRE(scene.SetLevel(saved + 2));
    auto again = scene.applied->OpenApplied(hero);
    REQUIRE(again);
    CHECK(again.Value() == opened.Value());
    CHECK(SameEditorPackageContent(first, scene.applied->StampApplied(hero)));
    // 임시 패키지는 열린 패키지와 헷갈리지 않는다.
    CHECK(scene.rig.Packages().Find(hero)->package != opened.Value());

    REQUIRE(held.Value().Revert(DiscardTitle));
    CHECK(scene.Hero()->level == saved && isNull());
    REQUIRE(scene.SetLevel(saved + 3));
    REQUIRE(held.Value().Apply());
    CHECK(isNull() && !SameEditorPackageContent(first, scene.applied->StampApplied(hero)));
    REQUIRE(scene.SetLevel(saved + 4));
    opened = scene.applied->OpenApplied(hero);
    REQUIRE(opened);
    CHECK(levelOf(opened.Value()) == saved + 3);

    REQUIRE(scene.rig.Save(HeroEditId));
    scene.Tick();
    CHECK(isNull());
    REQUIRE(scene.SetLevel(saved + 5));
    opened = scene.applied->OpenApplied(hero);
    REQUIRE(opened);
    CHECK(levelOf(opened.Value()) == saved + 4);
    held.Value().Reset();
    CHECK(isNull());
}

TEST(ShellAppliedEdits_OpenerReadsTheAppliedState) {
    AppliedScene scene;
    REQUIRE(scene.Prepare());
    const AssetId hero = FixedId(HeroEditId);
    EditorPackageSet& packages = scene.rig.Packages();
    ObjectRegistry& registry = packages.Registry();
    const ObjectAccessContext access = packages.Access();
    uint64 opens = 0;
    AppliedDependencyOpener other(packages, opens, scene.applied.Get(), AssetId{});
    AppliedDependencyOpener self(packages, opens, scene.applied.Get(), hero);
    AppliedDependencyOpener plain(packages, opens, nullptr, AssetId{});
    const ObjectHandle package = packages.Find(hero)->package;
    auto asset = registry.FindChild(access, package, "");
    REQUIRE(asset);
    AppliedDependencyOpener* const all[] = {&other, &self, &plain};
    const auto readsTheOpenPackage = [&](AppliedDependencyOpener& opener) noexcept {
        auto opened = opener.Open(hero, nullptr);
        auto followed = opener.Substitute(asset.Value());
        return opened && opened.Value() == package && followed && followed.Value() == asset.Value();
    };
    for (AppliedDependencyOpener* opener : all) {
        CHECK(readsTheOpenPackage(*opener));
    }

    auto held = scene.applied->Hold(hero, FixedId(PreviewEditId), true);
    REQUIRE(held);
    const int32 saved = scene.Hero()->level;
    REQUIRE(scene.SetLevel(saved + 1));
    CHECK(readsTheOpenPackage(self) && readsTheOpenPackage(plain));
    auto opened = other.Open(hero, nullptr);
    auto followed = other.Substitute(asset.Value());
    REQUIRE(opened && followed);
    CHECK(!(opened.Value() == package) && !(followed.Value() == asset.Value()));
    auto child = registry.FindChild(access, opened.Value(), "");
    REQUIRE(child);
    CHECK(child.Value() == followed.Value());
    // 이미 적용한 판이면 그대로다.
    auto again = other.Substitute(followed.Value());
    REQUIRE(again);
    CHECK(again.Value() == followed.Value());
    const EditableAsset* applied = Pointer<EditableAsset>(registry, followed.Value());
    REQUIRE(applied != nullptr);
    CHECK(applied->level == saved);

    REQUIRE(held.Value().Apply());
    CHECK(readsTheOpenPackage(other));
}

} // namespace shell_applied_edits_tests_file

#endif
