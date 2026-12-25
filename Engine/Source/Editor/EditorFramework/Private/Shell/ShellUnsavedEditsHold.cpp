#include "ShellUnsavedEdits.h"

#include "ShellUnsavedEditsHost.h"

#include <AssetDatabase/EditorPackageSet.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <EditorFramework/EditorFrameworkLog.h>

// 편집 창이 붙잡은 에셋의 적용한 상태와 미리보기 에셋이다(Docs/Design/MaterialEditor 12.4절).
namespace rocks::editor {

usize ShellUnsavedEdits::FindHeld(AssetId asset) const noexcept {
    usize at = 0;
    while (at < held_.Size() && !(held_[at].asset == asset)) {
        ++at;
    }

    return at;
}

bool ShellUnsavedEdits::IsFrozen(const EditorPackageInfo& package) const noexcept {
    const usize at = FindHeld(package.id);
    return at < held_.Size() &&
           !(held_[at].package == package.package && held_[at].generation == package.generation);
}

bool ShellUnsavedEdits::HasUnapplied(AssetId asset) const noexcept {
    const EditorPackageInfo* package = packages_.Find(asset);
    return package != nullptr && IsFrozen(*package);
}

bool ShellUnsavedEdits::HasPreview(AssetId asset) const noexcept {
    const usize at = FindHeld(asset);
    return at < held_.Size() && !held_[at].preview.path.View().IsEmpty();
}

Result<void> ShellUnsavedEdits::Hold(AssetId asset, AssetId preview, bool live) noexcept {
    if (!started_) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    const EditorPackageInfo* package = packages_.Find(asset);
    if (package == nullptr) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    if (FindHeld(asset) < held_.Size()) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    Held added(allocator_);
    added.asset = asset;
    added.package = package->package;
    added.generation = package->generation;
    added.preview.asset = preview;
    added.live = live;
    const bool canCopy = CanCopy(*package);
    if (auto pushed = held_.TryPushBack(Move(added)); !pushed) {
        return pushed;
    }

    // 꺼 둔 채로 열어도 처음 모습은 보인다.
    if (canCopy && !host_.IsEditing()) {
        WritePreview(held_[held_.Size() - 1]);
    }

    return Result<void>::Success();
}

void ShellUnsavedEdits::Release(AssetId asset) noexcept {
    const usize at = FindHeld(asset);
    if (at == held_.Size()) {
        return;
    }

    Edit& preview = held_[at].preview;
    if (!preview.path.View().IsEmpty()) {
        if (auto dropped = host_.UseSaved(preview.asset); !dropped) {
            Log::Error(LogEditorFramework, "The preview of {Asset} could not be removed ({Error})",
                       asset, ErrorCodeName(dropped.Error()));
        }

        // 자리가 없으면 다음 시작이 파일을 지운다.
        (void)retired_.TryPushBack(Move(preview.path));
        ++revision_;
    }

    (void)held_.TryRemoveAt(at);
}

void ShellUnsavedEdits::SetLive(AssetId asset, bool live) noexcept {
    if (const usize at = FindHeld(asset); at < held_.Size()) {
        held_[at].live = live;
    }
}

void ShellUnsavedEdits::SetUse(AssetId asset, const AssetCopyUse& use) noexcept {
    const usize at = FindHeld(asset);
    if (at == held_.Size() || held_[at].use == use) {
        return;
    }

    Held& held = held_[at];
    const bool viewsNode =
        !(use.previewNode == Guid{}) && !(use.previewNode == held.use.previewNode);
    held.use = use;
    const Edit& preview = held.preview;
    if (preview.path.View().IsEmpty()) {
        return;
    }

    const EditorPackageInfo* package = packages_.Find(asset);
    if (viewsNode && package != nullptr && CanCopy(*package) && !IsCurrent(held, *package)) {
        // 새 사본이 use도 넘긴다.
        held.needsCopy = true;
        return;
    }

    // 원천이 옮긴 뒤에는 실패하지 않게 자리를 먼저 잡는다.
    Result<void> used = refresh_.TryEnsureCapacity(refresh_.Size() + 1);
    if (used) {
        used = host_.UsePreviewCopy(preview.asset, asset, preview.path.View(), use);
    }

    if (!used) {
        Log::Error(LogEditorFramework,
                   "The preview of {Asset} could not be prepared for the mesh {Mesh} and the node "
                   "{Node} ({Error})",
                   asset, use.shownOn, use.previewNode, ErrorCodeName(used.Error()));
        return;
    }

    (void)refresh_.TryPushBack(preview.asset);
}

Result<void> ShellUnsavedEdits::ShowApplied(AssetId asset) noexcept {
    const usize at = FindHeld(asset);
    const EditorPackageInfo* package = packages_.Find(asset);
    if (at == held_.Size() || package == nullptr) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    if (host_.IsEditing()) {
        return Result<void>::Failure(ErrorCode::Busy);
    }

    // 레벨은 쓸 수 없는 사본 대신 저장된 모습에 머문다. 적용한 것으로 알리지 않는다. 파일이 아직
    // 없는 패키지는 어디에도 보이지 않으므로 적용한 상태로 적기만 한다.
    if (package->dirty && !package->unresolved.IsEmpty()) {
        Log::Error(LogEditorFramework,
                   "{Asset} refers to {Count} asset(s) that could not be found, so its changes "
                   "cannot be shown in the viewport",
                   asset, static_cast<uint64>(package->unresolved.Size()));
        return Result<void>::Failure(ErrorCode::DependencyFailed);
    }

    const ObjectHandle oldPackage = held_[at].package;
    const uint64 oldGeneration = held_[at].generation;
    const bool wasCurrent = !IsFrozen(*package);
    const usize oldEdit = FindEdit(asset);
    const bool hadEdit = oldEdit < edits_.Size();
    const ObjectHandle oldEditPackage = hadEdit ? edits_[oldEdit].package : ObjectHandle{};
    const uint64 oldEditGeneration = hadEdit ? edits_[oldEdit].generation : 0;
    held_[at].package = package->package;
    held_[at].generation = package->generation;
    Result<void> shown = Result<void>::Success();
    usize edit = oldEdit;
    if (IsShowable(*package)) {
        shown = FindOrAddEdit(asset, edit);
        // 앞의 사본이 아직 나오는 중이어도 기다리지 않는다. 그 사이의 변경이 섞이지 않게 한다.
        if (shown) {
            shown = WriteCopyOf(asset, edits_[edit]);
        }
    } else if (edit < edits_.Size() && !package->dirty) {
        shown = ReturnToSaved(edit);
    }

    if (!shown) {
        if (!wasCurrent) {
            held_[at].package = oldPackage;
            held_[at].generation = oldGeneration;
        }

        // 쓰지 못한 상태를 이미 쓴 것으로 두지 않는다. 붙잡기를 풀면 다음 Tick이 다시 쓴다.
        if (edit < edits_.Size()) {
            edits_[edit].package = oldEditPackage;
            edits_[edit].generation = oldEditGeneration;
        }

        return shown;
    }

    const EditorPackageInfo* current = packages_.Find(asset);
    if (current != nullptr && CanCopy(*current) &&
        !(held_[at].preview.package == current->package &&
          held_[at].preview.generation == current->generation)) {
        WritePreview(held_[at]);
    }

    return Result<void>::Success();
}

void ShellUnsavedEdits::AcceptCurrent(AssetId asset, bool isShown) noexcept {
    const usize at = FindHeld(asset);
    const EditorPackageInfo* package = packages_.Find(asset);
    if (at == held_.Size() || package == nullptr) {
        return;
    }

    held_[at].package = package->package;
    held_[at].generation = package->generation;
    if (const usize edit = FindEdit(asset); isShown && edit < edits_.Size()) {
        edits_[edit].package = package->package;
        edits_[edit].generation = package->generation;
    }
}

bool ShellUnsavedEdits::NeedsPreview(const Held& held) const noexcept {
    // 꺼 둔 채로 열어도 처음 모습은 쓴다(끌기 도중에 열었으면 끌기가 끝난 뒤다).
    const bool isWanted = held.live || held.needsCopy || held.preview.package.IsNull();
    const EditorPackageInfo* package = isWanted ? packages_.Find(held.asset) : nullptr;
    if (package == nullptr || IsCurrent(held, *package)) {
        return false;
    }

    // 앞의 모습이 나온 다음 마지막 상태를 보낸다(STD319).
    return (held.preview.path.View().IsEmpty() || !host_.IsUpdating()) && CanCopy(*package);
}

void ShellUnsavedEdits::WritePreviews() noexcept {
    for (Held& held : held_) {
        if (NeedsPreview(held)) {
            WritePreview(held);
        }
    }
}

bool ShellUnsavedEdits::IsCurrent(const Held& held, const EditorPackageInfo& package) noexcept {
    return held.preview.package == package.package && held.preview.generation == package.generation;
}

void ShellUnsavedEdits::WritePreview(Held& held) noexcept {
    held.needsCopy = false;
    if (auto written = WriteCopyOf(held.asset, held.preview); !written) {
        Log::Warning(LogEditorFramework,
                     "The preview of {Asset} could not be updated ({Error}); the next change tries "
                     "again",
                     held.asset, ErrorCodeName(written.Error()));
    }
}

Result<void> ShellUnsavedEdits::Prepare(AssetId asset) noexcept {
    const EditorPackageInfo* before = packages_.Find(asset);
    if (before == nullptr) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    // 패키지를 더 열 수 있어 정보 참조는 무효가 된다.
    const uint64 oldGeneration = before->generation;
    const bool wasDirty = before->dirty;
    const Result<void> prepared = host_.PrepareCopy(asset);
    const EditorPackageInfo* after = packages_.Find(asset);
    if (after == nullptr || after->generation == oldGeneration) {
        return prepared.IsOk() ? Result<void>::Success() : Result<void>::Failure(prepared.Error());
    }

    // 맞추는 일은 사용자의 변경이 아니다. 저장된 상태로 돌아온 패키지는 맞춘 뒤에도 깨끗하다.
    if (!wasDirty && after->dirty) {
        (void)packages_.SetDirty(asset, false);
        after = packages_.Find(asset);
    }

    // 앞의 세대에 맞췄던 상태는 새 세대에도 맞는다.
    if (const usize at = FindHeld(asset); at < held_.Size()) {
        Held& held = held_[at];
        held.generation = held.generation == oldGeneration ? after->generation : held.generation;
        held.preview.generation =
            held.preview.generation == oldGeneration ? after->generation : held.preview.generation;
    }

    if (const usize at = FindEdit(asset); at < edits_.Size()) {
        Edit& edit = edits_[at];
        edit.generation = edit.generation == oldGeneration ? after->generation : edit.generation;
    }

    return prepared.IsOk() ? Result<void>::Success() : Result<void>::Failure(prepared.Error());
}

} // namespace rocks::editor
