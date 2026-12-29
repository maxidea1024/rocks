#include "ShellUnsavedEditsTestSupport.h"

#include <Base/Compiler.h>
#include <EditorFramework/Shell/ShellAppliedEdits.h>

// 저장하지 않은 에셋 변경 보이기의 시험이다(Docs/Design/RocksStrata 50.6절): 상태마다 하는 일,
// 고치는 도중과 앞의 것을 기다리는 동안의 합치기, 실패 뒤 다시, 사본 파일 지우기.
#if ROCKS_WITH_EDITOR_DATA

namespace shell_unsaved_edits_tests_file {

using namespace rocks;
using namespace rocks::shell_unsaved_edits_test;
using editor::AssetShownState;
using editor::UnshownEditsReason;

bool CopyPath(StringView path, String& out) noexcept {
    return out.TryAssign(path).IsOk();
}

// 고치면 사본을 쓰고 한 번 알린다. 같은 세대는 다시 하지 않고, 더 고치면 새 이름으로 쓴 뒤 옛
// 파일을 지운다. 고치지 않은 에셋은 건드리지 않는다.
TEST(ShellUnsavedEdits_ShowsEachChange) {
    EditsScene rig;
    REQUIRE(rig.Prepare());
    ShellUnsavedEdits edits(rig.env.allocator, rig.Packages(), platform::PhysicalFileSystem(),
                            rig.SavedDirectory(), rig.host);
    REQUIRE(rig.Edit(HeroEditId, 5));
    edits.Tick();
    CHECK(rig.host.useCalls == 0 && !edits.HasPendingWork());

    edits.Start();
    CHECK(edits.HasPendingWork());
    edits.Tick();
    CHECK(rig.host.useCalls == 1 && rig.host.refreshCalls == 1 && !edits.HasPendingWork());
    REQUIRE(rig.host.refreshed.Size() == 1);
    CHECK(rig.host.refreshed[0] == FixedId(HeroEditId));
    CHECK(rig.host.PathOf(OtherEditId).IsEmpty() && rig.CopyCount() == 1);
    String first(rig.env.allocator);
    REQUIRE(CopyPath(rig.host.PathOf(HeroEditId), first));
    CHECK(rig.FileExists(first.View()));
    CHECK(rig.Packages().Find(FixedId(HeroEditId))->dirty);

    edits.Tick();
    CHECK(rig.host.useCalls == 1 && rig.host.refreshCalls == 1);

    REQUIRE(rig.Edit(HeroEditId, 6));
    REQUIRE(rig.Edit(OtherEditId, 7));
    edits.Tick();
    CHECK(rig.host.useCalls == 3 && rig.host.refreshCalls == 2 && rig.host.refreshed.Size() == 2);
    CHECK(!(rig.host.PathOf(HeroEditId) == first.View()));
    edits.Tick();
    CHECK(!rig.FileExists(first.View()) && rig.CopyCount() == 2);
}

// 보이는 편집본마다 번호가 있고, 저장된 모습으로 돌아가면 0이다. 돌아가는 알림이 늦으면 그동안은
// 돌리는 중이다.
TEST(ShellUnsavedEdits_NumbersShownVersions) {
    EditsScene rig;
    REQUIRE(rig.Prepare());
    ShellUnsavedEdits edits(rig.env.allocator, rig.Packages(), platform::PhysicalFileSystem(),
                            rig.SavedDirectory(), rig.host);
    edits.Start();
    CHECK(edits.VersionOf(FixedId(HeroEditId)) == 0);
    uint64 revision = edits.Revision();
    REQUIRE(rig.Edit(HeroEditId, 5));
    edits.Tick();
    const uint64 first = edits.VersionOf(FixedId(HeroEditId));
    CHECK(first != 0 && first != ShellUnsavedEdits::ReturningVersion);
    CHECK(edits.VersionOf(FixedId(OtherEditId)) == 0);
    CHECK(edits.Revision() != revision);
    revision = edits.Revision();
    edits.Tick();
    CHECK(edits.Revision() == revision);

    // 거부된 사본은 번호를 바꾸지 않는다.
    rig.host.useError = ErrorCode::OutOfMemory;
    REQUIRE(rig.Edit(HeroEditId, 6));
    edits.Tick();
    CHECK(edits.VersionOf(FixedId(HeroEditId)) == first);
    rig.host.useError = ErrorCode::None;
    REQUIRE(rig.Edit(HeroEditId, 7));
    edits.Tick();
    CHECK(edits.VersionOf(FixedId(HeroEditId)) != first);

    REQUIRE(rig.Save(HeroEditId));
    rig.host.refreshError = ErrorCode::OutOfMemory;
    edits.Tick();
    CHECK(edits.VersionOf(FixedId(HeroEditId)) == ShellUnsavedEdits::ReturningVersion);
    revision = edits.Revision();
    rig.host.refreshError = ErrorCode::None;
    edits.Tick();
    CHECK(edits.VersionOf(FixedId(HeroEditId)) == 0);
    CHECK(edits.Revision() != revision);
}

// 화면이 지금 문서와 같은지 답한다: 고친 뒤와 준비하는 동안은 옛 모습이고, 다 나오면 같다. 처음부터
// 쓰지 못한 변경은 저장된 모습이다.
TEST(ShellUnsavedEdits_ShownStateFollowsTheScreen) {
    EditsScene rig;
    REQUIRE(rig.Prepare());
    const AssetId hero = FixedId(HeroEditId);
    ShellUnsavedEdits edits(rig.env.allocator, rig.Packages(), platform::PhysicalFileSystem(),
                            rig.SavedDirectory(), rig.host);
    CHECK(edits.ShownState(hero) == AssetShownState::SavedOnly);
    edits.Start();
    CHECK(edits.ShownState(hero) == AssetShownState::Current);
    CHECK(edits.ShownState(AssetId{}) == AssetShownState::SavedOnly);

    // 첫 편집본을 쓰지 못하면 화면은 저장된 모습으로 남는다.
    rig.host.useError = ErrorCode::OutOfMemory;
    REQUIRE(rig.Edit(HeroEditId, 5));
    CHECK(edits.ShownState(hero) == AssetShownState::Outdated);
    edits.Tick();
    CHECK(edits.ShownState(hero) == AssetShownState::SavedOnly);
    rig.host.useError = ErrorCode::None;

    // 그대로 저장하면 저장한 파일을 viewport에 알릴 때까지 옛 모습이다.
    rig.host.hasShownSaved = false;
    REQUIRE(rig.Save(HeroEditId));
    CHECK(edits.ShownState(hero) == AssetShownState::Outdated);
    edits.Tick();
    CHECK(edits.ShownState(hero) == AssetShownState::Outdated);
    rig.host.hasShownSaved = true;
    CHECK(edits.ShownState(hero) == AssetShownState::Current);

    REQUIRE(rig.Edit(HeroEditId, 6));
    CHECK(edits.ShownState(hero) == AssetShownState::Outdated);
    rig.host.isUpdating = true;
    edits.Tick();
    CHECK(edits.ShownState(hero) == AssetShownState::Outdated);
    rig.host.isUpdating = false;
    CHECK(edits.ShownState(hero) == AssetShownState::Current);

    // 앞의 편집본이 보이는 동안 쓰지 못한 변경은 보이지 않는다.
    rig.host.useError = ErrorCode::OutOfMemory;
    REQUIRE(rig.Edit(HeroEditId, 7));
    edits.Tick();
    CHECK(edits.ShownState(hero) == AssetShownState::Outdated);
    rig.host.useError = ErrorCode::None;

    // 저장하면 저장된 모습으로 돌아갈 때까지 옛 모습이다. 알리지 못한 동안도 같다.
    REQUIRE(rig.Save(HeroEditId));
    CHECK(edits.ShownState(hero) == AssetShownState::Outdated);
    rig.host.refreshError = ErrorCode::OutOfMemory;
    edits.Tick();
    CHECK(edits.ShownState(hero) == AssetShownState::Outdated);
    rig.host.refreshError = ErrorCode::None;
    edits.Tick();
    CHECK(edits.ShownState(hero) == AssetShownState::Current);
}

// 고치는 도중에는 쓰지 않는다. 앞의 편집본이 나올 때까지의 변경은 마지막 상태 하나로 합쳐진다. 다른
// 에셋의 첫 편집본은 기다리지 않는다.
TEST(ShellUnsavedEdits_WaitsAndMerges) {
    EditsScene rig;
    REQUIRE(rig.Prepare());
    ShellUnsavedEdits edits(rig.env.allocator, rig.Packages(), platform::PhysicalFileSystem(),
                            rig.SavedDirectory(), rig.host);
    edits.Start();
    rig.host.isEditing = true;
    REQUIRE(rig.Edit(HeroEditId, 5));
    edits.Tick();
    CHECK(rig.host.useCalls == 0 && !edits.HasPendingWork());
    rig.host.isEditing = false;
    edits.Tick();
    CHECK(rig.host.useCalls == 1);

    rig.host.isUpdating = true;
    REQUIRE(rig.Edit(HeroEditId, 6));
    edits.Tick();
    REQUIRE(rig.Edit(HeroEditId, 7));
    REQUIRE(rig.Edit(OtherEditId, 8));
    edits.Tick();
    CHECK(rig.host.useCalls == 2 && !rig.host.PathOf(OtherEditId).IsEmpty());
    CHECK(!edits.HasPendingWork());

    rig.host.isUpdating = false;
    CHECK(edits.HasPendingWork());
    edits.Tick();
    CHECK(rig.host.useCalls == 3);
    REQUIRE(rig.host.refreshed.Size() == 1);
    CHECK(rig.host.refreshed[0] == FixedId(HeroEditId));
}

// 정한 에셋은 끄는 도중에도 쓴다. 그 사본은 맞추지 않고 쓰고, 끝나면 맞춰서 한 번 더 쓴다. 앞의
// 것을 기다리는 규칙은 같다. 취소하면 도중이라도 저장된 모습으로 돌아간다.
TEST(ShellUnsavedEdits_ShowsChosenAssetsWhileEditing) {
    EditsScene rig;
    REQUIRE(rig.Prepare());
    ShellUnsavedEdits edits(rig.env.allocator, rig.Packages(), platform::PhysicalFileSystem(),
                            rig.SavedDirectory(), rig.host);
    edits.Start();
    REQUIRE(edits.SetShownWhileEditing(FixedId(HeroEditId), true));
    REQUIRE(edits.SetShownWhileEditing(FixedId(HeroEditId), true));
    rig.host.isEditing = true;
    REQUIRE(rig.Edit(HeroEditId, 5));
    REQUIRE(rig.Edit(OtherEditId, 5));
    CHECK(edits.HasPendingWork());
    edits.Tick();
    CHECK(rig.host.useCalls == 1 && rig.host.prepareCalls == 0);
    CHECK(!rig.host.PathOf(HeroEditId).IsEmpty() && rig.host.PathOf(OtherEditId).IsEmpty());
    CHECK(!edits.HasPendingWork());

    rig.host.isUpdating = true;
    REQUIRE(rig.Edit(HeroEditId, 6));
    edits.Tick();
    CHECK(rig.host.useCalls == 1);
    rig.host.isUpdating = false;
    edits.Tick();
    CHECK(rig.host.useCalls == 2 && rig.host.prepareCalls == 0);

    // 끝나면 둘 다 쓴다. 정한 에셋은 값이 그대로여도 맞춰서 쓴다.
    rig.host.isEditing = false;
    CHECK(edits.HasPendingWork());
    edits.Tick();
    CHECK(rig.host.useCalls == 4 && rig.host.prepareCalls == 2);
    edits.Tick();
    CHECK(rig.host.useCalls == 4 && !edits.HasPendingWork());

    rig.host.isEditing = true;
    REQUIRE(rig.Edit(HeroEditId, 7));
    edits.Tick();
    CHECK(rig.host.useCalls == 5);
    REQUIRE(rig.Packages().SetDirty(FixedId(HeroEditId), false));
    edits.Tick();
    CHECK(rig.host.PathOf(HeroEditId).IsEmpty());

    REQUIRE(edits.SetShownWhileEditing(FixedId(HeroEditId), false));
    REQUIRE(rig.Edit(HeroEditId, 8));
    edits.Tick();
    CHECK(rig.host.useCalls == 5 && !edits.HasPendingWork());
}

// 저장하면 ForgetSaved가 편집본을 떼고 따로 알리지 않는다. 알림이 오지 않은 저장(내용이 같다)과
// 버리고 닫기는 Tick이 떼고 알린다. 저장 뒤 또 고쳤으면 편집본을 둔다.
TEST(ShellUnsavedEdits_ReturnsToSaved) {
    EditsScene rig;
    REQUIRE(rig.Prepare());
    ShellUnsavedEdits edits(rig.env.allocator, rig.Packages(), platform::PhysicalFileSystem(),
                            rig.SavedDirectory(), rig.host);
    edits.Start();
    const AssetId hero[] = {FixedId(HeroEditId)};

    REQUIRE(rig.Edit(HeroEditId, 5));
    edits.Tick();
    REQUIRE(rig.Save(HeroEditId));
    edits.ForgetSaved(hero);
    CHECK(rig.host.PathOf(HeroEditId).IsEmpty() && rig.host.refreshCalls == 1);
    edits.Tick();
    CHECK(rig.host.refreshCalls == 1 && rig.CopyCount() == 0);

    REQUIRE(rig.Edit(HeroEditId, 6));
    edits.Tick();
    REQUIRE(rig.Save(HeroEditId));
    REQUIRE(rig.Edit(HeroEditId, 7));
    edits.ForgetSaved(hero);
    CHECK(!rig.host.PathOf(HeroEditId).IsEmpty());
    edits.Tick();
    CHECK(rig.host.useCalls == 3 && rig.host.refreshCalls == 3);

    REQUIRE(rig.Save(HeroEditId));
    edits.Tick();
    CHECK(rig.host.PathOf(HeroEditId).IsEmpty() && rig.host.refreshCalls == 4);

    // 기다리는 동안에도 되돌리기는 바로 한다.
    REQUIRE(rig.Edit(HeroEditId, 8));
    edits.Tick();
    rig.host.isUpdating = true;
    REQUIRE(rig.Packages().Close(FixedId(HeroEditId)));
    edits.Tick();
    CHECK(rig.host.PathOf(HeroEditId).IsEmpty() && rig.host.refreshCalls == 6);
    edits.Tick();
    CHECK(rig.host.refreshCalls == 6 && rig.CopyCount() == 0);
}

// 원천이 거부하면 앞의 편집본을 두고 다음 변경에 다시 한다. 알리기와 되돌리기의 실패는 다음
// Tick이 다시 한다.
TEST(ShellUnsavedEdits_FailuresTryAgain) {
    EditsScene rig;
    REQUIRE(rig.Prepare());
    ShellUnsavedEdits edits(rig.env.allocator, rig.Packages(), platform::PhysicalFileSystem(),
                            rig.SavedDirectory(), rig.host);
    edits.Start();
    REQUIRE(rig.Edit(HeroEditId, 5));
    edits.Tick();
    String first(rig.env.allocator);
    REQUIRE(CopyPath(rig.host.PathOf(HeroEditId), first));

    rig.host.useError = ErrorCode::OutOfMemory;
    REQUIRE(rig.Edit(HeroEditId, 6));
    edits.Tick();
    edits.Tick();
    CHECK(rig.host.useCalls == 2 && rig.host.refreshCalls == 1 && rig.CopyCount() == 1);
    CHECK(rig.host.PathOf(HeroEditId) == first.View() && !edits.HasPendingWork());

    rig.host.useError = ErrorCode::None;
    rig.host.refreshError = ErrorCode::OutOfMemory;
    REQUIRE(rig.Edit(HeroEditId, 7));
    edits.Tick();
    CHECK(rig.host.useCalls == 3 && rig.host.refreshCalls == 2 && edits.HasPendingWork());
    rig.host.refreshError = ErrorCode::None;
    edits.Tick();
    CHECK(rig.host.useCalls == 3 && rig.host.refreshCalls == 3 && !edits.HasPendingWork());

    rig.host.savedError = ErrorCode::OutOfMemory;
    REQUIRE(rig.Save(HeroEditId));
    CHECK(edits.HasPendingWork());
    edits.Tick();
    CHECK(!rig.host.PathOf(HeroEditId).IsEmpty() && rig.host.refreshCalls == 3);
    CHECK(edits.HasPendingWork());
    rig.host.savedError = ErrorCode::None;
    edits.Tick();
    CHECK(rig.host.PathOf(HeroEditId).IsEmpty() && rig.host.refreshCalls == 4);
}

// 쓰기 전에 저장할 때처럼 맞춘다. 그 일이 패키지를 더 열거나 이 패키지를 다시 고쳐도 사본은 하나다.
// 맞추지 못하면 쓰지 않고 다음 변경에 다시 한다.
TEST(ShellUnsavedEdits_PreparesLikeSave) {
    EditsScene rig;
    REQUIRE(rig.Prepare());
    ShellUnsavedEdits edits(rig.env.allocator, rig.Packages(), platform::PhysicalFileSystem(),
                            rig.SavedDirectory(), rig.host);
    edits.Start();
    auto path = ParseLogicalPath(rig.env.allocator, NewEditPath);
    REQUIRE(path);
    bool hasOpened = false;
    rig.host.onPrepare = Delegate<Result<void>(AssetId)>::CreateLambda(
        [&rig, &path, &hasOpened](AssetId asset) noexcept {
            if (!hasOpened) {
                hasOpened = true;
                auto created = rig.Packages().Create(
                    path.Value(), GeneratedType<EditableAsset>::Id(), FixedId(NewEditId));
                if (!created) {
                    return Result<void>::Failure(created.Error());
                }
            }

            return rig.Packages().MarkDirty(asset);
        });
    REQUIRE(rig.Edit(HeroEditId, 5));
    edits.Tick();
    CHECK(rig.host.prepareCalls == 1 && rig.host.useCalls == 1 && !edits.HasPendingWork());
    edits.Tick();
    CHECK(rig.host.prepareCalls == 1 && rig.host.useCalls == 1 && rig.CopyCount() == 1);

    rig.host.prepareError = ErrorCode::NotFound;
    REQUIRE(rig.Edit(HeroEditId, 6));
    edits.Tick();
    edits.Tick();
    CHECK(rig.host.prepareCalls == 2 && rig.host.useCalls == 1 && !edits.HasPendingWork());
    rig.host.prepareError = ErrorCode::None;
    REQUIRE(rig.Edit(HeroEditId, 7));
    edits.Tick();
    CHECK(rig.host.prepareCalls == 3 && rig.host.useCalls == 2);
}

// 원천이 읽는 동안에는 파일을 지우지 않는다. 다 읽으면 지우고, 끝까지 남은 파일은 다음 시작이
// 지운다.
TEST(ShellUnsavedEdits_DeletesUnreadFiles) {
    EditsScene rig;
    REQUIRE(rig.Prepare());
    {
        ShellUnsavedEdits edits(rig.env.allocator, rig.Packages(), platform::PhysicalFileSystem(),
                                rig.SavedDirectory(), rig.host);
        edits.Start();
        rig.host.holdsFiles = true;
        REQUIRE(rig.Edit(HeroEditId, 5));
        edits.Tick();
        REQUIRE(rig.Edit(HeroEditId, 6));
        edits.Tick();
        edits.Tick();
        CHECK(rig.CopyCount() == 2);
        rig.host.holdsFiles = false;
        edits.Tick();
        CHECK(rig.CopyCount() == 1);
        rig.host.holdsFiles = true;
    }

    CHECK(rig.host.copies.IsEmpty() && rig.CopyCount() == 1);
    rig.host.holdsFiles = false;
    ShellUnsavedEdits edits(rig.env.allocator, rig.Packages(), platform::PhysicalFileSystem(),
                            rig.SavedDirectory(), rig.host);
    edits.Start();
    CHECK(rig.CopyCount() == 0);
    edits.Tick();
    CHECK(rig.CopyCount() == 1);
}

// 파일이 없는 새 패키지와 쓰기 보호 패키지는 다루지 않는다.
TEST(ShellUnsavedEdits_SkipsUnshowable) {
    EditsScene rig;
    REQUIRE(rig.Prepare());
    ShellUnsavedEdits edits(rig.env.allocator, rig.Packages(), platform::PhysicalFileSystem(),
                            rig.SavedDirectory(), rig.host);
    edits.Start();
    auto path = ParseLogicalPath(rig.env.allocator, NewEditPath);
    REQUIRE(path);
    REQUIRE(rig.Packages().Create(path.Value(), GeneratedType<EditableAsset>::Id(),
                                  FixedId(NewEditId)));
    REQUIRE(rig.Packages().Find(FixedId(NewEditId))->dirty);
    REQUIRE(rig.Edit(OtherEditId, 5));
    REQUIRE(rig.Packages().MarkWriteProtected(FixedId(OtherEditId)));
    CHECK(edits.WhyUnshown(FixedId(NewEditId)) == UnshownEditsReason::NoFile);
    CHECK(edits.WhyUnshown(FixedId(OtherEditId)) == UnshownEditsReason::ReadOnly);
    CHECK(edits.WhyUnshown(FixedId(HeroEditId)) == UnshownEditsReason::None);
    CHECK(!edits.HasPendingWork());
    edits.Tick();
    CHECK(rig.host.useCalls == 0 && rig.host.refreshCalls == 0 && rig.CopyCount() == 0);

    // 처음 저장한 다음부터는 보인다.
    REQUIRE(rig.Save(NewEditId));
    REQUIRE(rig.Edit(NewEditId, 6));
    CHECK(edits.WhyUnshown(FixedId(NewEditId)) == UnshownEditsReason::None);
    edits.Tick();
    CHECK(rig.host.useCalls == 1 && !rig.host.PathOf(NewEditId).IsEmpty());
}

// 붙잡은 에셋은 고쳐도 레벨에 보이지 않고 미리보기 에셋만 다시 쓴다. 적용하면 레벨에 보인다. 저장된
// 상태로 되돌아온 뒤에도 적용해야 저장된 파일로 돌아간다.
TEST(ShellUnsavedEdits_HeldAssetWaitsForApply) {
    EditsScene rig;
    REQUIRE(rig.Prepare());
    ShellUnsavedEdits edits(rig.env.allocator, rig.Packages(), platform::PhysicalFileSystem(),
                            rig.SavedDirectory(), rig.host);
    const AssetId hero = FixedId(HeroEditId);
    const AssetId preview = FixedId(PreviewEditId);
    CHECK(edits.Hold(hero, preview, true).Error() == ErrorCode::NotReady);
    edits.Start();
    REQUIRE(edits.Hold(hero, preview, true));
    CHECK(edits.Hold(hero, preview, true).Error() == ErrorCode::AlreadyExists);
    // 고치지 않은 에셋도 바로 미리보기가 있다.
    CHECK(edits.HasPreview(hero) && !edits.HasUnapplied(hero));
    CHECK(rig.host.previewCalls == 1 && rig.host.useCalls == 0);
    REQUIRE(rig.host.copies.Size() == 1);
    CHECK(rig.host.copies[0].asset == preview && rig.host.copies[0].original == hero);
    edits.Tick();
    CHECK(rig.host.refreshed.Size() == 1 && rig.host.refreshed[0] == preview);

    REQUIRE(rig.Edit(HeroEditId, 5));
    CHECK(edits.HasUnapplied(hero) && edits.HasPendingWork());
    edits.Tick();
    CHECK(rig.host.previewCalls == 2 && rig.host.useCalls == 0 && !edits.HasPendingWork());
    CHECK(edits.VersionOf(hero) == 0);

    rig.host.isEditing = true;
    CHECK(edits.ShowApplied(hero).Error() == ErrorCode::Busy);
    CHECK(edits.HasUnapplied(hero));
    rig.host.isEditing = false;
    REQUIRE(edits.ShowApplied(hero));
    CHECK(!edits.HasUnapplied(hero) && edits.VersionOf(hero) != 0);
    CHECK(rig.host.useCalls == 1 && rig.host.previewCalls == 2);
    edits.Tick();
    CHECK(rig.host.useCalls == 1 && rig.host.refreshed.Size() == 1);
    CHECK(rig.host.refreshed[0] == hero);

    // undo가 저장된 상태로 돌아온 것과 같다: 깨끗하지만 레벨은 적용한 모습이다.
    REQUIRE(rig.Edit(HeroEditId, 0));
    REQUIRE(rig.Packages().SetDirty(hero, false));
    edits.Tick();
    CHECK(edits.HasUnapplied(hero) && !rig.host.PathOf(HeroEditId).IsEmpty());
    REQUIRE(edits.ShowApplied(hero));
    CHECK(rig.host.PathOf(HeroEditId).IsEmpty() && !edits.HasUnapplied(hero));

    edits.Release(hero);
    CHECK(rig.host.copies.IsEmpty() && !edits.HasPreview(hero));
    edits.Tick();
    CHECK(rig.CopyCount() == 0);
}

// 미리보기를 쓰는 이를 주면 사본 대신 그것이 쓴 파일을 보인다. 쓰지 못하면 앞의 미리보기가 남고,
// 레벨에 보이는 적용한 상태는 언제나 에셋의 사본이다.
TEST(ShellUnsavedEdits_HeldPreviewWriter) {
    EditsScene rig;
    REQUIRE(rig.Prepare());
    ShellUnsavedEdits edits(rig.env.allocator, rig.Packages(), platform::PhysicalFileSystem(),
                            rig.SavedDirectory(), rig.host);
    const AssetId hero = FixedId(HeroEditId);
    const AssetId preview = FixedId(PreviewEditId);
    struct Calls {
        uint32 count = 0;
        ErrorCode error = ErrorCode::None;
        AssetId asset{};
        AssetId preview{};
    };

    Calls calls;
    auto writer =
        editor::AssetPreviewWriter::CreateLambda([&calls](EditorPackageSet& packages, AssetId asset,
                                                          AssetId made, StringView path) noexcept {
            ++calls.count;
            calls.asset = asset;
            calls.preview = made;
            return calls.error == ErrorCode::None ? packages.WriteAliasCopy(asset, made, path)
                                                  : Result<void>::Failure(calls.error);
        });
    edits.Start();
    REQUIRE(edits.Hold(hero, preview, true, Move(writer)));
    CHECK(calls.count == 1 && calls.asset == hero && calls.preview == preview);
    CHECK(edits.HasPreview(hero) && rig.host.previewCalls == 1);
    String shown(rig.env.allocator);
    REQUIRE(CopyPath(rig.host.PathOf(PreviewEditId), shown));
    CHECK(rig.FileExists(shown.View()));

    calls.error = ErrorCode::NotReady;
    REQUIRE(rig.Edit(HeroEditId, 5));
    edits.Tick();
    CHECK(calls.count == 2 && rig.host.previewCalls == 1);
    CHECK(rig.host.PathOf(PreviewEditId) == shown.View() && rig.FileExists(shown.View()));

    calls.error = ErrorCode::None;
    REQUIRE(rig.Edit(HeroEditId, 6));
    edits.Tick();
    CHECK(calls.count == 3 && rig.host.previewCalls == 2);
    CHECK(!(rig.host.PathOf(PreviewEditId) == shown.View()));

    REQUIRE(edits.ShowApplied(hero));
    CHECK(calls.count == 3 && rig.host.useCalls == 1);
    edits.Release(hero);
    CHECK(calls.count == 3 && rig.host.PathOf(PreviewEditId).IsEmpty());
}

// 바탕이 있는 미리보기다: 바탕을 먼저 쓰고, 고칠 때는 미리보기만 쓴다. 보는 방식은 둘에 같이
// 넘긴다. 만드는 데 쓴 에셋이 바뀌면 둘 다 다시 쓴다.
struct BasedPreview {
    explicit BasedPreview(EditsScene& scene) noexcept : order(scene.env.allocator) {
    }

    editor::AssetPreviewWriter Writer() noexcept {
        return editor::AssetPreviewWriter::CreateLambda([this](EditorPackageSet& packages,
                                                               AssetId asset, AssetId made,
                                                               StringView path) noexcept {
            CHECK(order.TryPushBack(made));
            const bool isBase = made == FixedId(PreviewBaseEditId);
            const ErrorCode error = isBase ? baseError : ErrorCode::None;
            return error == ErrorCode::None ? packages.WriteAliasCopy(asset, made, path)
                                            : Result<void>::Failure(error);
        });
    }

    editor::AssetPreviewBase Base() noexcept {
        return {.asset = FixedId(PreviewBaseEditId), .writer = Writer()};
    }

    // 쓴 순서다.
    Array<AssetId> order;
    ErrorCode baseError = ErrorCode::None;
};

TEST(ShellUnsavedEdits_HeldPreviewBase) {
    constexpr Guid Node{0x4e, 1};
    EditsScene rig;
    REQUIRE(rig.Prepare());
    BasedPreview based(rig);
    ShellUnsavedEdits edits(rig.env.allocator, rig.Packages(), platform::PhysicalFileSystem(),
                            rig.SavedDirectory(), rig.host);
    edits.Start();
    const AssetId hero = FixedId(HeroEditId);
    const AssetId preview = FixedId(PreviewEditId);
    const AssetId base = FixedId(PreviewBaseEditId);
    CHECK(edits.Hold(hero, preview, true, based.Writer(), {.asset = base, .writer = {}}).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(edits.Hold(hero, preview, true, based.Writer(), {.asset = {}, .writer = based.Writer()})
              .Error() == ErrorCode::InvalidArgument);
    REQUIRE(edits.Hold(hero, preview, true, based.Writer(), based.Base()));
    REQUIRE(based.order.Size() == 2);
    CHECK(based.order[0] == base && based.order[1] == preview);
    edits.Tick();
    CHECK(rig.host.refreshed.Contains(base) && rig.host.refreshed.Contains(preview));
    String basePath(rig.env.allocator);
    REQUIRE(basePath.TryAssign(rig.host.PathOf(PreviewBaseEditId)));

    // 고치면 미리보기만 쓴다.
    REQUIRE(rig.Edit(HeroEditId, 5));
    edits.Tick();
    REQUIRE(based.order.Size() == 3);
    CHECK(based.order[2] == preview);
    CHECK(rig.host.PathOf(PreviewBaseEditId) == basePath.View());

    // 보는 방식은 둘에 넘긴다.
    REQUIRE(edits.SetUse(hero, {.previewNode = Node}));
    CHECK(rig.host.UseOf(PreviewEditId).previewNode == Node);
    CHECK(rig.host.UseOf(PreviewBaseEditId).previewNode == Node);
    CHECK(based.order.Size() == 3);
    edits.Tick();

    // 미리보기에 넘기지 못한 노드는 바탕에도 남지 않는다.
    rig.host.refusedPreview = preview;
    CHECK(edits.SetUse(hero, {.previewNode = Guid{0x4e, 2}}).Error() == ErrorCode::IoError);
    CHECK(rig.host.UseOf(PreviewEditId).previewNode == Node);
    CHECK(rig.host.UseOf(PreviewBaseEditId).previewNode == Node);
    rig.host.refusedPreview = {};
    edits.Tick();

    // 다른 에셋이 바뀌면 고친 것이 없고 꺼 두었어도 둘 다 쓴다.
    edits.SetLive(hero, false);
    const usize before = based.order.Size();
    edits.RenewPreview(hero);
    CHECK(edits.HasPendingWork() && edits.IsUpdating());
    edits.Tick();
    REQUIRE(based.order.Size() == before + 2);
    CHECK(based.order[before] == base && based.order[before + 1] == preview);
    CHECK(!(rig.host.PathOf(PreviewBaseEditId) == basePath.View()));
    edits.Tick();
    CHECK(based.order.Size() == before + 2 && !edits.HasPendingWork());

    edits.Release(hero);
    CHECK(rig.host.PathOf(PreviewEditId).IsEmpty());
    CHECK(rig.host.PathOf(PreviewBaseEditId).IsEmpty());
}

// 바탕을 쓰지 못하면 미리보기도 앞의 것 그대로다. 다음 변경이 둘 다 다시 쓴다.
TEST(ShellUnsavedEdits_FailedPreviewBase) {
    EditsScene rig;
    REQUIRE(rig.Prepare());
    BasedPreview based(rig);
    ShellUnsavedEdits edits(rig.env.allocator, rig.Packages(), platform::PhysicalFileSystem(),
                            rig.SavedDirectory(), rig.host);
    edits.Start();
    const AssetId hero = FixedId(HeroEditId);
    REQUIRE(edits.Hold(hero, FixedId(PreviewEditId), true, based.Writer(), based.Base()));
    edits.Tick();
    String shown(rig.env.allocator);
    REQUIRE(shown.TryAssign(rig.host.PathOf(PreviewEditId)));
    based.baseError = ErrorCode::NotReady;
    edits.RenewPreview(hero);
    edits.Tick();
    CHECK(based.order.Size() == 3 && rig.host.PathOf(PreviewEditId) == shown.View());
    CHECK(!edits.HasPendingWork() && !edits.IsUpdating());

    based.baseError = ErrorCode::None;
    REQUIRE(rig.Edit(HeroEditId, 5));
    edits.Tick();
    REQUIRE(based.order.Size() == 5);
    CHECK(based.order[3] == FixedId(PreviewBaseEditId));
    CHECK(!(rig.host.PathOf(PreviewEditId) == shown.View()));
}

// 끄는 도중에도 보이기로 한 에셋을 붙잡았으면 미리보기만 따라간다. 레벨은 적용한 상태 그대로다.
// 끝나면 맞춰서 한 번 더 쓴다.
TEST(ShellUnsavedEdits_HeldPreviewFollowsTheDrag) {
    EditsScene rig;
    REQUIRE(rig.Prepare());
    ShellUnsavedEdits edits(rig.env.allocator, rig.Packages(), platform::PhysicalFileSystem(),
                            rig.SavedDirectory(), rig.host);
    edits.Start();
    const AssetId hero = FixedId(HeroEditId);
    REQUIRE(edits.Hold(hero, FixedId(PreviewEditId), true));
    REQUIRE(edits.SetShownWhileEditing(hero, true));
    edits.Tick();
    REQUIRE(rig.host.previewCalls == 1);
    // 처음 모습도 맞춰서 썼다(만들고 저장한 에셋이라 연 뒤로 바뀌었다).
    const uint32 prepared = rig.host.prepareCalls;
    rig.host.isEditing = true;
    REQUIRE(rig.Edit(HeroEditId, 5));
    CHECK(edits.HasPendingWork());
    edits.Tick();
    CHECK(rig.host.previewCalls == 2 && rig.host.useCalls == 0);
    CHECK(rig.host.prepareCalls == prepared);
    CHECK(!edits.HasPendingWork());

    // 앞의 모습이 나오기 전에는 다음 것을 쓰지 않는다.
    rig.host.isUpdating = true;
    REQUIRE(rig.Edit(HeroEditId, 6));
    edits.Tick();
    CHECK(rig.host.previewCalls == 2);
    rig.host.isUpdating = false;
    edits.Tick();
    CHECK(rig.host.previewCalls == 3);

    rig.host.isEditing = false;
    CHECK(edits.HasPendingWork());
    edits.Tick();
    CHECK(rig.host.previewCalls == 4 && rig.host.useCalls == 0);
    CHECK(rig.host.prepareCalls == prepared + 1);
    CHECK(!edits.HasPendingWork() && edits.HasUnapplied(hero));
}

// 쓰기 보호한 에셋은 사본을 만들지 않지만, 따로 쓰는 미리보기는 만든다. 저장할 수 없는 다른
// 까닭이면 그것도 만들지 않는다.
TEST(ShellUnsavedEdits_WriterShowsProtectedAssets) {
    EditsScene rig;
    REQUIRE(rig.Prepare());
    ShellUnsavedEdits edits(rig.env.allocator, rig.Packages(), platform::PhysicalFileSystem(),
                            rig.SavedDirectory(), rig.host);
    edits.Start();
    const AssetId hero = FixedId(HeroEditId);
    const AssetId preview = FixedId(PreviewEditId);
    REQUIRE(rig.Packages().MarkWriteProtected(hero));
    REQUIRE(edits.Hold(hero, preview, true));
    CHECK(!edits.HasPreview(hero));
    CHECK(edits.WhyNoPreview(hero) == UnshownEditsReason::ReadOnly);
    edits.Release(hero);
    CHECK(edits.WhyNoPreview(hero) == UnshownEditsReason::None);

    uint32 count = 0;
    REQUIRE(edits.Hold(
        hero, preview, true,
        editor::AssetPreviewWriter::CreateLambda([&count](EditorPackageSet& packages, AssetId asset,
                                                          AssetId made, StringView path) noexcept {
            ++count;
            return packages.WriteAliasCopy(asset, made, path);
        })));
    CHECK(count == 1 && edits.HasPreview(hero));
    CHECK(edits.WhyNoPreview(hero) == UnshownEditsReason::None);
    edits.Release(hero);
}

// 따라가기를 끄면 미리보기는 그대로고, 켜거나 적용하면 지금 상태로 맞는다. 붙잡기를 풀면 적용하지
// 않은 변경이 다른 에셋처럼 보인다.
TEST(ShellUnsavedEdits_HeldPreviewCanStop) {
    EditsScene rig;
    REQUIRE(rig.Prepare());
    ShellUnsavedEdits edits(rig.env.allocator, rig.Packages(), platform::PhysicalFileSystem(),
                            rig.SavedDirectory(), rig.host);
    edits.Start();
    const AssetId hero = FixedId(HeroEditId);
    REQUIRE(edits.Hold(hero, FixedId(PreviewEditId), false));
    CHECK(rig.host.previewCalls == 1);
    REQUIRE(rig.Edit(HeroEditId, 5));
    edits.Tick();
    CHECK(rig.host.previewCalls == 1);
    REQUIRE(edits.ShowApplied(hero));
    CHECK(rig.host.previewCalls == 2 && rig.host.useCalls == 1);

    REQUIRE(rig.Edit(HeroEditId, 6));
    edits.Tick();
    CHECK(rig.host.previewCalls == 2);
    edits.SetLive(hero, true);
    CHECK(edits.HasPendingWork());
    edits.Tick();
    CHECK(rig.host.previewCalls == 3 && rig.host.useCalls == 1);

    edits.Release(hero);
    edits.Tick();
    CHECK(rig.host.useCalls == 2);
}

// 따라가기를 끈 창은 고친 것을 검사한 뒤 스스로 미리보기를 맞춘다. 맞출 수 없으면 거짓이고, 다시
// 물으면 맞춘다.
TEST(ShellUnsavedEdits_UpdatesTheHeldPreviewOnRequest) {
    EditsScene rig;
    REQUIRE(rig.Prepare());
    ShellUnsavedEdits edits(rig.env.allocator, rig.Packages(), platform::PhysicalFileSystem(),
                            rig.SavedDirectory(), rig.host);
    edits.Start();
    const AssetId hero = FixedId(HeroEditId);
    const auto updated = [&edits, hero]() noexcept {
        auto result = edits.UpdatePreview(hero);
        return result && result.Value();
    };
    const auto waits = [&edits, hero]() noexcept {
        auto result = edits.UpdatePreview(hero);
        return result && !result.Value();
    };
    CHECK(edits.UpdatePreview(hero).Error() == ErrorCode::NotFound);
    REQUIRE(edits.Hold(hero, FixedId(PreviewEditId), false));
    CHECK(rig.host.previewCalls == 1 && updated() && rig.host.previewCalls == 1);

    REQUIRE(rig.Edit(HeroEditId, 5));
    edits.Tick();
    CHECK(rig.host.previewCalls == 1);
    CHECK(updated() && rig.host.previewCalls == 2);
    CHECK(updated() && rig.host.previewCalls == 2);
    edits.Tick();
    // 레벨에는 보이지 않는다.
    CHECK(rig.host.previewCalls == 2 && rig.host.useCalls == 0 && edits.HasUnapplied(hero));

    // 고치는 도중이나 앞의 모습이 나오는 중에는 기다린다. 청한 것을 기억하지 않는다.
    REQUIRE(rig.Edit(HeroEditId, 6));
    rig.host.isEditing = true;
    CHECK(waits());
    rig.host.isEditing = false;
    rig.host.isUpdating = true;
    CHECK(waits());
    rig.host.isUpdating = false;
    edits.Tick();
    CHECK(rig.host.previewCalls == 2);
    CHECK(updated() && rig.host.previewCalls == 3);

    // 쓰지 못했으면 다시 부를 때 다시 쓴다.
    REQUIRE(rig.Edit(HeroEditId, 7));
    rig.host.previewError = ErrorCode::IoError;
    CHECK(edits.UpdatePreview(hero).Error() == ErrorCode::IoError);
    rig.host.previewError = ErrorCode::None;
    CHECK(updated());

    // 편집 없이 바뀐 값은 세대가 같아도 다시 쓴다. 기다리는 규칙은 같다.
    const uint32 beforeDerived = rig.host.previewCalls;
    CHECK(updated() && rig.host.previewCalls == beforeDerived);
    rig.host.isUpdating = true;
    auto derived = edits.UpdatePreview(hero, editor::PreviewChange::Derived);
    CHECK(derived && !derived.Value() && rig.host.previewCalls == beforeDerived);
    rig.host.isUpdating = false;
    derived = edits.UpdatePreview(hero, editor::PreviewChange::Derived);
    CHECK(derived && derived.Value() && rig.host.previewCalls == beforeDerived + 1);

    // 적용만 하면 미리보기는 그대로다.
    REQUIRE(rig.Edit(HeroEditId, 8));
    const uint32 previewCalls = rig.host.previewCalls;
    REQUIRE(edits.ShowApplied(hero, editor::ApplyPreview::Keep));
    edits.Tick();
    CHECK(!edits.HasUnapplied(hero) && rig.host.useCalls == 1);
    CHECK(rig.host.previewCalls == previewCalls);
    CHECK(updated() && rig.host.previewCalls == previewCalls + 1);

    REQUIRE(rig.Packages().MarkWriteProtected(hero));
    CHECK(edits.UpdatePreview(hero).Error() == ErrorCode::DependencyFailed);
}

// 창이 첫 미리보기도 맡으면 Tick이 스스로 쓰지 않는다. 다시 따라가게 하면 되돌아온다.
TEST(ShellUnsavedEdits_FirstPreviewCanWaitForTheRequest) {
    EditsScene rig;
    REQUIRE(rig.Prepare());
    ShellUnsavedEdits edits(rig.env.allocator, rig.Packages(), platform::PhysicalFileSystem(),
                            rig.SavedDirectory(), rig.host);
    edits.Start();
    const AssetId hero = FixedId(HeroEditId);
    edits.UpdateOnRequestOnly(hero);
    // 고치는 도중이라 붙잡을 때 쓰지 못한다.
    rig.host.isEditing = true;
    REQUIRE(edits.Hold(hero, FixedId(PreviewEditId), false));
    edits.UpdateOnRequestOnly(hero);
    rig.host.isEditing = false;
    CHECK(!edits.HasPendingWork());
    edits.Tick();
    CHECK(rig.host.previewCalls == 0 && !edits.HasPreview(hero));
    auto updated = edits.UpdatePreview(hero, editor::PreviewChange::Derived);
    CHECK(updated && updated.Value());
    CHECK(rig.host.previewCalls == 1 && edits.HasPreview(hero));
    REQUIRE(rig.Edit(HeroEditId, 5));
    edits.Tick();
    CHECK(rig.host.previewCalls == 1);
    edits.SetLive(hero, true);
    edits.Tick();
    CHECK(rig.host.previewCalls == 2);
}

// 저장할 때 맞추는 일이 세대를 올려도 적용하지 않은 변경으로 보지 않는다. 적용한 상태로 되돌렸다고
// 적으면 레벨을 다시 쓰지 않는다. 쓰지 못한 적용은 적용한 상태를 바꾸지 않는다.
TEST(ShellUnsavedEdits_HeldKeepsAppliedState) {
    EditsScene rig;
    REQUIRE(rig.Prepare());
    ShellUnsavedEdits edits(rig.env.allocator, rig.Packages(), platform::PhysicalFileSystem(),
                            rig.SavedDirectory(), rig.host);
    edits.Start();
    const AssetId hero = FixedId(HeroEditId);
    REQUIRE(edits.Hold(hero, FixedId(PreviewEditId), true));
    rig.host.onPrepare = Delegate<Result<void>(AssetId)>::CreateLambda(
        [&rig](AssetId asset) noexcept { return rig.Packages().MarkDirty(asset); });
    REQUIRE(rig.Edit(HeroEditId, 5));
    edits.Tick();
    REQUIRE(edits.ShowApplied(hero));
    CHECK(!edits.HasUnapplied(hero));
    const uint32 useCalls = rig.host.useCalls;
    const uint32 previewCalls = rig.host.previewCalls;
    edits.Tick();
    CHECK(rig.host.useCalls == useCalls && rig.host.previewCalls == previewCalls);

    REQUIRE(rig.Edit(HeroEditId, 6));
    edits.AcceptCurrent(hero, true);
    edits.Tick();
    CHECK(!edits.HasUnapplied(hero) && rig.host.useCalls == useCalls);

    rig.host.useError = ErrorCode::OutOfMemory;
    REQUIRE(rig.Edit(HeroEditId, 7));
    CHECK(edits.ShowApplied(hero).Error() == ErrorCode::OutOfMemory);
    CHECK(edits.HasUnapplied(hero));
    rig.host.useError = ErrorCode::None;
    REQUIRE(edits.ShowApplied(hero));
    CHECK(!edits.HasUnapplied(hero) && rig.host.useCalls == useCalls + 2);
    CHECK(edits.ShowApplied(FixedId(OtherEditId)).Error() == ErrorCode::NotFound);
}

// 저장할 때 맞추는 값은 실행 취소에 들지 않는다. undo로 저장된 상태에 돌아와도 미리보기를 쓰기 전에
// 다시 맞추고, 맞춘 뒤에도 패키지는 깨끗하다. 여는 것만으로도 저장할 것이 생기지 않는다.
TEST(ShellUnsavedEdits_PreparesAfterUndoToSaved) {
    EditsScene rig;
    REQUIRE(rig.Prepare());
    ShellUnsavedEdits edits(rig.env.allocator, rig.Packages(), platform::PhysicalFileSystem(),
                            rig.SavedDirectory(), rig.host);
    edits.Start();
    const AssetId hero = FixedId(HeroEditId);
    // 머티리얼의 참조 목록처럼 level에서 정해지는 값이다. 다를 때만 쓴다.
    int32 derived = 0;
    rig.host.onPrepare =
        Delegate<Result<void>(AssetId)>::CreateLambda([&rig, &derived](AssetId asset) noexcept {
            auto* value = Pointer<EditableAsset>(rig.Packages().Registry(),
                                                 RepresentativeOf(rig.Packages(), HeroEditId));
            if (value == nullptr || derived == value->level) {
                return Result<void>::Success();
            }

            derived = value->level;
            return rig.Packages().MarkDirty(asset);
        });
    REQUIRE(edits.Hold(hero, FixedId(PreviewEditId), true));
    CHECK(!rig.Packages().Find(hero)->dirty);

    REQUIRE(rig.Edit(HeroEditId, 5));
    edits.Tick();
    CHECK(derived == 5 && rig.host.previewCalls == 2);
    REQUIRE(rig.Edit(HeroEditId, 0));
    REQUIRE(rig.Packages().SetDirty(hero, false));
    edits.Tick();
    CHECK(derived == 0 && rig.host.previewCalls == 3);
    CHECK(!rig.Packages().Find(hero)->dirty && edits.HasUnapplied(hero));
    CHECK(!edits.HasPendingWork());
    REQUIRE(edits.ShowApplied(hero));
    CHECK(!edits.HasUnapplied(hero) && rig.host.previewCalls == 3 && rig.host.useCalls == 0);
}

// 쓰지 못한 적용은 이미 쓴 것으로 남지 않는다. 붙잡기를 풀면 다른 에셋처럼 다시 쓴다.
TEST(ShellUnsavedEdits_ReleaseWritesAfterFailedApply) {
    EditsScene rig;
    REQUIRE(rig.Prepare());
    ShellUnsavedEdits edits(rig.env.allocator, rig.Packages(), platform::PhysicalFileSystem(),
                            rig.SavedDirectory(), rig.host);
    edits.Start();
    const AssetId hero = FixedId(HeroEditId);
    REQUIRE(edits.Hold(hero, FixedId(PreviewEditId), true));
    REQUIRE(rig.Edit(HeroEditId, 5));
    rig.host.useError = ErrorCode::IoError;
    CHECK(edits.ShowApplied(hero).Error() == ErrorCode::IoError && edits.HasUnapplied(hero));
    rig.host.useError = ErrorCode::None;
    edits.Release(hero);
    edits.Tick();
    CHECK(!rig.host.PathOf(HeroEditId).IsEmpty());
}

// 끌기 도중에 연 창은 끌기가 끝난 뒤 처음 모습을 쓴다. Live Update를 꺼 두었어도 같다.
TEST(ShellUnsavedEdits_FirstPreviewWaitsForTheDrag) {
    EditsScene rig;
    REQUIRE(rig.Prepare());
    ShellUnsavedEdits edits(rig.env.allocator, rig.Packages(), platform::PhysicalFileSystem(),
                            rig.SavedDirectory(), rig.host);
    edits.Start();
    const AssetId hero = FixedId(HeroEditId);
    rig.host.isEditing = true;
    REQUIRE(edits.Hold(hero, FixedId(PreviewEditId), false));
    CHECK(!edits.HasPreview(hero));
    rig.host.isEditing = false;
    CHECK(edits.HasPendingWork());
    edits.Tick();
    CHECK(edits.HasPreview(hero) && rig.host.previewCalls == 1);
    REQUIRE(rig.Edit(HeroEditId, 5));
    edits.Tick();
    CHECK(rig.host.previewCalls == 1);
}

// 미리보기를 보이는 메시를 바꾸면 같은 사본을 새 용도로 다시 읽힌다. 따라가기를 꺼 두었어도 같고,
// 같은 메시면 아무 일도 없다. 넘기지 못한 메시는 다음에 사본을 쓸 때 넘긴다.
TEST(ShellUnsavedEdits_ShownOnReusesTheCopy) {
    EditsScene rig;
    REQUIRE(rig.Prepare());
    ShellUnsavedEdits edits(rig.env.allocator, rig.Packages(), platform::PhysicalFileSystem(),
                            rig.SavedDirectory(), rig.host);
    edits.Start();
    const AssetId hero = FixedId(HeroEditId);
    const AssetId mesh = FixedId(OtherEditId);
    CHECK(edits.SetUse(hero, {.shownOn = mesh}).Error() == ErrorCode::NotFound);
    REQUIRE(edits.Hold(hero, FixedId(PreviewEditId), false));
    CHECK(rig.host.ShownOn(PreviewEditId).IsNull());
    edits.Tick();
    REQUIRE(rig.host.refreshCalls == 1);
    String path(rig.env.allocator);
    REQUIRE(path.TryAssign(rig.host.PathOf(PreviewEditId)));

    REQUIRE(edits.SetUse(hero, {.shownOn = mesh}));
    CHECK(rig.host.ShownOn(PreviewEditId) == mesh);
    CHECK(rig.host.PathOf(PreviewEditId) == path.View());
    CHECK(rig.host.previewCalls == 2 && edits.HasPendingWork() && edits.IsUpdating());
    edits.Tick();
    REQUIRE(rig.host.refreshCalls == 2 && rig.host.refreshed.Size() == 1);
    CHECK(rig.host.refreshed[0] == FixedId(PreviewEditId));
    CHECK(rig.FileExists(path.View()));
    CHECK(!edits.IsUpdating());
    REQUIRE(edits.SetUse(hero, {.shownOn = mesh}));
    CHECK(rig.host.previewCalls == 2 && !edits.HasPendingWork());

    rig.host.previewError = ErrorCode::OutOfMemory;
    CHECK(edits.SetUse(hero, {}).Error() == ErrorCode::OutOfMemory);
    CHECK(rig.host.ShownOn(PreviewEditId) == mesh && !edits.HasPendingWork());
    rig.host.previewError = ErrorCode::None;
    edits.SetLive(hero, true);
    REQUIRE(rig.Edit(HeroEditId, 5));
    edits.Tick();
    CHECK(rig.host.ShownOn(PreviewEditId).IsNull());
    CHECK(!(rig.host.PathOf(PreviewEditId) == path.View()));
}

// 사본을 쓰기 전에 정한 메시는 첫 사본에 실린다.
TEST(ShellUnsavedEdits_ShownOnWaitsForTheFirstCopy) {
    EditsScene rig;
    REQUIRE(rig.Prepare());
    ShellUnsavedEdits edits(rig.env.allocator, rig.Packages(), platform::PhysicalFileSystem(),
                            rig.SavedDirectory(), rig.host);
    edits.Start();
    const AssetId hero = FixedId(HeroEditId);
    rig.host.isEditing = true;
    REQUIRE(edits.Hold(hero, FixedId(PreviewEditId), true));
    REQUIRE(edits.SetUse(hero, {.shownOn = FixedId(OtherEditId)}));
    CHECK(rig.host.previewCalls == 0);
    rig.host.isEditing = false;
    edits.Tick();
    CHECK(rig.host.previewCalls == 1);
    CHECK(rig.host.ShownOn(PreviewEditId) == FixedId(OtherEditId));
}

// 볼 노드는 낡은 사본에 없을 수 있다. 꺼 두었어도 고르면 한 번 새로 쓰고, 멈출 때와 사본이 지금
// 상태일 때는 같은 파일을 다시 읽힌다. 고치는 도중이면 끝난 뒤에 쓰고, 그동안 갱신 중이다.
TEST(ShellUnsavedEdits_ViewedNodeUpdatesTheCopyOnce) {
    constexpr Guid FirstNode{0x4e, 1};
    constexpr Guid SecondNode{0x4e, 2};
    EditsScene rig;
    REQUIRE(rig.Prepare());
    ShellUnsavedEdits edits(rig.env.allocator, rig.Packages(), platform::PhysicalFileSystem(),
                            rig.SavedDirectory(), rig.host);
    edits.Start();
    const AssetId hero = FixedId(HeroEditId);
    REQUIRE(edits.Hold(hero, FixedId(PreviewEditId), false));
    edits.Tick();
    String path(rig.env.allocator);
    REQUIRE(path.TryAssign(rig.host.PathOf(PreviewEditId)));
    REQUIRE(rig.Edit(HeroEditId, 5));
    edits.Tick();
    CHECK(rig.host.PathOf(PreviewEditId) == path.View());

    rig.host.isEditing = true;
    REQUIRE(edits.SetUse(hero, {.previewNode = FirstNode}));
    CHECK(rig.host.UseOf(PreviewEditId) == AssetCopyUse{} && edits.IsUpdating());
    rig.host.isEditing = false;
    CHECK(edits.HasPendingWork());
    edits.Tick();
    CHECK(rig.host.UseOf(PreviewEditId).previewNode == FirstNode);
    CHECK(!(rig.host.PathOf(PreviewEditId) == path.View()));
    REQUIRE(path.TryAssign(rig.host.PathOf(PreviewEditId)));

    REQUIRE(edits.SetUse(hero, {.previewNode = SecondNode}));
    CHECK(rig.host.UseOf(PreviewEditId).previewNode == SecondNode);
    edits.Tick();
    CHECK(rig.host.PathOf(PreviewEditId) == path.View());

    REQUIRE(rig.Edit(HeroEditId, 6));
    edits.Tick();
    REQUIRE(edits.SetUse(hero, {}));
    CHECK(rig.host.UseOf(PreviewEditId) == AssetCopyUse{});
    edits.Tick();
    CHECK(rig.host.PathOf(PreviewEditId) == path.View() && !edits.HasPendingWork());

    // 고치는 도중이 아니면 고른 자리에서 쓴다.
    REQUIRE(edits.SetUse(hero, {.previewNode = FirstNode}));
    CHECK(rig.host.UseOf(PreviewEditId).previewNode == FirstNode && edits.IsUpdating());
    CHECK(!(rig.host.PathOf(PreviewEditId) == path.View()));
}

// 볼 노드를 넘기지 못하면 앞에 보던 노드 그대로다. 새 사본을 쓰지 못해도, 같은 사본을 다시 읽히지
// 못해도 같다. 쓰지 못한 사본은 낡은 것으로 치므로 다음에 고를 때 다시 쓴다.
TEST(ShellUnsavedEdits_RefusedNodeKeepsTheOldOne) {
    constexpr Guid OldNode{0x4e, 1};
    constexpr Guid NewNode{0x4e, 2};
    EditsScene rig;
    REQUIRE(rig.Prepare());
    ShellUnsavedEdits edits(rig.env.allocator, rig.Packages(), platform::PhysicalFileSystem(),
                            rig.SavedDirectory(), rig.host);
    edits.Start();
    const AssetId hero = FixedId(HeroEditId);
    REQUIRE(edits.Hold(hero, FixedId(PreviewEditId), false));
    edits.Tick();
    REQUIRE(edits.SetUse(hero, {.previewNode = OldNode}));
    edits.Tick();
    String path(rig.env.allocator);
    REQUIRE(path.TryAssign(rig.host.PathOf(PreviewEditId)));

    rig.host.previewError = ErrorCode::IoError;
    CHECK(edits.SetUse(hero, {.previewNode = NewNode}).Error() == ErrorCode::IoError);
    REQUIRE(rig.Edit(HeroEditId, 5));
    CHECK(edits.SetUse(hero, {.previewNode = NewNode}).Error() == ErrorCode::IoError);
    CHECK(rig.host.UseOf(PreviewEditId).previewNode == OldNode);
    CHECK(rig.host.PathOf(PreviewEditId) == path.View() && !edits.IsUpdating());

    rig.host.previewError = ErrorCode::None;
    REQUIRE(edits.SetUse(hero, {.previewNode = NewNode}));
    CHECK(rig.host.UseOf(PreviewEditId).previewNode == NewNode);
    CHECK(!(rig.host.PathOf(PreviewEditId) == path.View()));
}

// 가리키는 에셋을 찾지 못한 패키지는 사본을 쓸 수 없다. 레벨이 그대로이므로 적용도 실패로 알린다.
TEST(ShellUnsavedEdits_RefusesToApplyBrokenReferences) {
    EditsScene rig;
    Sources sources(rig.env.allocator);
    REQUIRE(rig.env.Ready() && MakeSources(rig.env, sources));
    REQUIRE(rig.scene.Prepare(rig.env, nullptr));
    // Base가 없는 프로젝트의 Hero다.
    REQUIRE(
        WriteContentFile(rig.env.allocator, rig.scene.project, "Hero.rasset", sources.hero.View()));
    REQUIRE(rig.scene.Open(rig.env));
    const AssetId hero = FixedId(HeroId);
    REQUIRE(rig.Packages().Open(hero));
    REQUIRE(!rig.Packages().Find(hero)->openUnresolved.IsEmpty());
    ShellUnsavedEdits edits(rig.env.allocator, rig.Packages(), platform::PhysicalFileSystem(),
                            rig.SavedDirectory(), rig.host);
    edits.Start();
    REQUIRE(edits.Hold(hero, FixedId(PreviewEditId), true));
    CHECK(!edits.HasPreview(hero));
    // 고친 것이 없으면 저장된 판이 곧 지금 판이다.
    CHECK(edits.WhyUnshown(hero) == UnshownEditsReason::None);
    REQUIRE(rig.Packages().MarkDirty(hero));
    CHECK(edits.WhyUnshown(hero) == UnshownEditsReason::MissingReference);
    CHECK(edits.ShowApplied(hero).Error() == ErrorCode::DependencyFailed);
    CHECK(edits.HasUnapplied(hero) && rig.host.copies.IsEmpty());
}

} // namespace shell_unsaved_edits_tests_file

#endif
