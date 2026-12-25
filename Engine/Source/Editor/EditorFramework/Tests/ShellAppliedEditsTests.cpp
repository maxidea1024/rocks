#include "ShellAppliedEditsTestSupport.h"

#include <Base/Compiler.h>

// 적용해야 레벨에 보이는 편집의 시험이다(Docs/Design/MaterialEditor 12.4절): 되돌리기가 적용한 값과
// 저장 상태를 되찾고, 적용·저장이 되돌릴 자리를 옮긴다.
#if ROCKS_WITH_EDITOR_DATA

namespace shell_applied_edits_tests_file {

using namespace rocks;
using namespace rocks::shell_unsaved_edits_test;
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

} // namespace shell_applied_edits_tests_file

#endif
