#include "ShellUnsavedEditsTestSupport.h"

// 저장하지 않은 에셋 변경 보이기의 시험이다(Docs/Design/RocksStrata 50.6절): 상태마다 하는 일,
// 고치는 도중과 앞의 것을 기다리는 동안의 합치기, 실패 뒤 다시, 사본 파일 지우기.
#if ROCKS_WITH_EDITOR_DATA

namespace shell_unsaved_edits_tests_file {

using namespace rocks;
using namespace rocks::shell_unsaved_edits_test;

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
    CHECK(!edits.HasPendingWork());
    edits.Tick();
    CHECK(rig.host.useCalls == 0 && rig.host.refreshCalls == 0 && rig.CopyCount() == 0);

    // 처음 저장한 다음부터는 보인다.
    REQUIRE(rig.Save(NewEditId));
    REQUIRE(rig.Edit(NewEditId, 6));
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
    // 고치지 않은 에셋도 바로 미리보기가 있다. 여는 것만으로는 저장할 때 맞추는 일을 하지 않는다.
    CHECK(edits.HasPreview(hero) && !edits.HasUnapplied(hero));
    CHECK(rig.host.previewCalls == 1 && rig.host.useCalls == 0 && rig.host.prepareCalls == 0);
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

} // namespace shell_unsaved_edits_tests_file

#endif
