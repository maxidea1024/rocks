#include "ShellUnsavedEdits.h"

#include "ShellUnsavedEditsHost.h"

#include <AssetDatabase/EditorPackageSet.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <EditorFramework/EditorFrameworkLog.h>
#include <EditorFramework/Shell/ShellAppliedEdits.h>

// 편집 창이 붙잡은 에셋의 적용한 상태와 미리보기 에셋이다(Docs/Design/MaterialEditor 12.4절).
namespace rocks::editor {

UnshownEditsReason
ShellUnsavedEdits::PreviewProblemOf(const Held& held,
                                    const EditorPackageInfo& package) const noexcept {
    const UnshownEditsReason problem = CopyProblemOf(package);
    const bool isOnlyProtected =
        problem == UnshownEditsReason::ReadOnly && !package.readOnly && held.writer.IsBound();
    if (!isOnlyProtected) {
        return problem;
    }

    return packages_.FirstUnresolved(package) == nullptr ? UnshownEditsReason::None
                                                         : UnshownEditsReason::MissingReference;
}

bool ShellUnsavedEdits::CanPreview(const Held& held,
                                   const EditorPackageInfo& package) const noexcept {
    return held.writer.IsBound() ? PreviewProblemOf(held, package) == UnshownEditsReason::None
                                 : CanCopy(package);
}

UnshownEditsReason ShellUnsavedEdits::WhyNoPreview(AssetId asset) const noexcept {
    const usize at = FindHeld(asset);
    const EditorPackageInfo* package = at < held_.Size() ? packages_.Find(asset) : nullptr;
    return package != nullptr ? PreviewProblemOf(held_[at], *package) : UnshownEditsReason::None;
}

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

Result<void> ShellUnsavedEdits::Hold(AssetId asset, AssetId preview, bool live,
                                     AssetPreviewWriter writer, AssetPreviewBase base) noexcept {
    if (!started_) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    if (base.asset.IsNull() == base.writer.IsBound()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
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
    added.writer = Move(writer);
    added.base.asset = base.asset;
    added.baseWriter = Move(base.writer);
    const bool canCopy = CanPreview(added, *package);
    if (auto pushed = held_.TryPushBack(Move(added)); !pushed) {
        return pushed;
    }

    // 꺼 둔 채로 열어도 처음 모습은 보인다.
    if (canCopy && !WaitsForEdit(asset)) {
        (void)WritePreview(held_[held_.Size() - 1]);
    }

    return Result<void>::Success();
}

void ShellUnsavedEdits::DropPreviewCopy(AssetId asset, Edit& copy) noexcept {
    if (copy.path.View().IsEmpty()) {
        return;
    }

    if (auto dropped = host_.UseSaved(copy.asset); !dropped) {
        Log::Error(LogEditorFramework, "The preview of {Asset} could not be removed ({Error})",
                   asset, ErrorCodeName(dropped.Error()));
    }

    // 자리가 없으면 다음 시작이 파일을 지운다.
    (void)retired_.TryPushBack(Move(copy.path));
    ++revision_;
}

void ShellUnsavedEdits::Release(AssetId asset) noexcept {
    const usize at = FindHeld(asset);
    if (at == held_.Size()) {
        return;
    }

    DropPreviewCopy(asset, held_[at].preview);
    DropPreviewCopy(asset, held_[at].base);
    (void)held_.TryRemoveAt(at);
}

void ShellUnsavedEdits::SetLive(AssetId asset, bool live) noexcept {
    if (const usize at = FindHeld(asset); at < held_.Size()) {
        held_[at].live = live;
        held_[at].writesFirst = held_[at].writesFirst || live;
    }
}

void ShellUnsavedEdits::UpdateOnRequestOnly(AssetId asset) noexcept {
    if (const usize at = FindHeld(asset); at < held_.Size()) {
        held_[at].live = false;
        held_[at].writesFirst = false;
    }
}

void ShellUnsavedEdits::RenewPreview(AssetId asset) noexcept {
    if (const usize at = FindHeld(asset); at < held_.Size()) {
        held_[at].isStale = true;
        held_[at].needsBase = true;
    }
}

Result<bool> ShellUnsavedEdits::UpdatePreview(AssetId asset, PreviewChange change) noexcept {
    using Updated = Result<bool>;
    const usize at = FindHeld(asset);
    const EditorPackageInfo* package = packages_.Find(asset);
    if (at == held_.Size() || package == nullptr) {
        return Updated::Failure(ErrorCode::NotFound);
    }

    Held& held = held_[at];
    if (!CanPreview(held, *package)) {
        return Updated::Failure(ErrorCode::DependencyFailed);
    }

    if (change == PreviewChange::Edited && !held.isBehind && IsCurrent(held, *package)) {
        return Updated::Success(true);
    }

    // 앞의 모습이 나온 다음 마지막 상태를 보낸다(STD319).
    if (WaitsForEdit(asset) || (!held.preview.path.View().IsEmpty() && host_.IsUpdating())) {
        return Updated::Success(false);
    }

    const Result<void> written = WritePreview(held);
    return written ? Updated::Success(true) : Updated::Failure(written.Error());
}

Result<void> ShellUnsavedEdits::SetUse(AssetId asset, const AssetCopyUse& use) noexcept {
    const usize at = FindHeld(asset);
    if (at == held_.Size()) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    Held& held = held_[at];
    if (held.use == use) {
        return Result<void>::Success();
    }

    const AssetCopyUse before = held.use;
    const bool viewsNode = !(use.previewNode == Guid{}) && !(use.previewNode == before.previewNode);
    held.use = use;
    if (held.preview.path.View().IsEmpty()) {
        return Result<void>::Success();
    }

    const EditorPackageInfo* package = packages_.Find(asset);
    const bool isOld = package == nullptr || held.isBehind || !IsCurrent(held, *package);
    const Result<void> used = viewsNode && isOld ? ShowNewCopy(held, package) : ReusePreview(held);
    if (!used) {
        // 볼 노드만 되돌린다. 메시와 멈추기는 다음에 쓰는 사본이 넘긴다.
        held.use = viewsNode ? before : use;
        // 바탕만 새 노드를 보이지 않게 한다. 이것도 실패하면 다음에 쓰는 사본이 넘긴다.
        if (viewsNode) {
            (void)UpdateBase(held);
        }

        Log::Error(LogEditorFramework,
                   "The preview of {Asset} could not be prepared for the mesh {Mesh} and the node "
                   "{Node} ({Error})",
                   asset, use.shownOn, use.previewNode, ErrorCodeName(used.Error()));
        return Result<void>::Failure(used.Error());
    }

    return Result<void>::Success();
}

Result<void> ShellUnsavedEdits::ShowNewCopy(Held& held, const EditorPackageInfo* package) noexcept {
    if (package == nullptr || !CanPreview(held, *package)) {
        return Result<void>::Failure(package == nullptr ? ErrorCode::NotFound
                                                        : ErrorCode::DependencyFailed);
    }

    if (WaitsForEdit(held.asset)) {
        held.needsCopy = true;
        return Result<void>::Success();
    }

    return WritePreview(held);
}

Result<void> ShellUnsavedEdits::UpdateBase(Held& held) noexcept {
    Edit& base = held.base;
    if (base.asset.IsNull()) {
        return Result<void>::Success();
    }

    if (held.needsBase) {
        auto written = ReplaceCopy(held.asset, base, &held);
        if (written) {
            held.needsBase = false;
            held.baseUse = held.use;
        }

        return written;
    }

    if (held.baseUse == held.use) {
        return Result<void>::Success();
    }

    if (auto reserved = refresh_.TryEnsureCapacity(refresh_.Size() + 1); !reserved) {
        return reserved;
    }

    if (auto used = host_.UsePreviewCopy(base.asset, held.asset, base.path.View(), held.use);
        !used) {
        return used;
    }

    held.baseUse = held.use;
    return refresh_.TryPushBack(base.asset);
}

Result<void> ShellUnsavedEdits::ReusePreview(Held& held) noexcept {
    if (auto based = UpdateBase(held); !based) {
        return based;
    }

    // 원천이 옮긴 뒤에는 실패하지 않게 자리를 먼저 잡는다.
    if (auto reserved = refresh_.TryEnsureCapacity(refresh_.Size() + 1); !reserved) {
        return reserved;
    }

    const Edit& preview = held.preview;
    if (auto used = host_.UsePreviewCopy(preview.asset, held.asset, preview.path.View(), held.use);
        !used) {
        return used;
    }

    return refresh_.TryPushBack(preview.asset);
}

Result<void> ShellUnsavedEdits::ShowApplied(AssetId asset, ApplyPreview preview) noexcept {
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
    const PackageUnresolvedImport* lost =
        package->dirty ? packages_.FirstUnresolved(*package) : nullptr;
    if (lost != nullptr) {
        Log::Error(LogEditorFramework,
                   "{Asset} refers to an asset that could not be found ({Target}), so its changes "
                   "cannot be shown in the viewport",
                   asset, lost->target);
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
            shown = WriteCopyOf(asset, edits_[edit], nullptr);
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

    const EditorPackageInfo* current =
        preview == ApplyPreview::Update ? packages_.Find(asset) : nullptr;
    if (current != nullptr && CanPreview(held_[at], *current) && !IsCurrent(held_[at], *current)) {
        (void)WritePreview(held_[at]);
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
    // 꺼 둔 채로 열어도 처음 모습은 쓴다(끌기 도중에 열었으면 끌기가 끝난 뒤다). 창이 맡았으면
    // 아니다.
    const bool isWanted = held.live || held.needsCopy || held.isStale ||
                          (held.writesFirst && held.preview.package.IsNull());
    const EditorPackageInfo* package = isWanted ? packages_.Find(held.asset) : nullptr;
    if (package == nullptr || IsCurrent(held, *package)) {
        return false;
    }

    // 앞의 모습이 나온 다음 마지막 상태를 보낸다(STD319).
    return (held.preview.path.View().IsEmpty() || !host_.IsUpdating()) &&
           CanPreview(held, *package);
}

void ShellUnsavedEdits::WritePreviews() noexcept {
    for (Held& held : held_) {
        if (!WaitsForEdit(held.asset) && NeedsPreview(held)) {
            (void)WritePreview(held);
        }
    }
}

bool ShellUnsavedEdits::IsCurrent(const Held& held,
                                  const EditorPackageInfo& package) const noexcept {
    const bool isLeftOver = held.preview.isUnprepared && !host_.IsEditing();
    return !held.isStale && !isLeftOver && held.preview.package == package.package &&
           held.preview.generation == package.generation;
}

bool ShellUnsavedEdits::OwesPreview(const Held& held) const noexcept {
    const bool isOwed = held.needsCopy || held.isStale;
    const EditorPackageInfo* package = isOwed ? packages_.Find(held.asset) : nullptr;
    return package != nullptr && !IsCurrent(held, *package) && CanPreview(held, *package);
}

Result<void> ShellUnsavedEdits::WritePreview(Held& held) noexcept {
    held.needsCopy = false;
    auto written = UpdateBase(held);
    // 바탕을 쓰지 못했어도 이 상태를 다시 하지 않게 적는다. 미리보기만 새로 쓰면 바탕과 어긋난다.
    held.isStale = false;
    if (written) {
        written = WriteCopyOf(held.asset, held.preview, &held);
    } else if (const EditorPackageInfo* package = packages_.Find(held.asset)) {
        held.preview.package = package->package;
        held.preview.generation = package->generation;
        held.preview.isUnprepared = false;
    }

    held.isBehind = !written;
    if (!written) {
        Log::Warning(LogEditorFramework,
                     "The preview of {Asset} could not be updated ({Error}); the next change tries "
                     "again",
                     held.asset, ErrorCodeName(written.Error()));
    }

    return written;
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
