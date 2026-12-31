#include "ShellUnsavedEdits.h"

#include "ShellUnsavedEditsHost.h"

#include <AssetDatabase/EditorPackageSet.h>
#include <Core/Diagnostics/Log.h>
#include <Core/FileError.h>
#include <Core/FileRead.h>
#include <Core/Move.h>
#include <Core/Text/StringBuilder.h>
#include <EditorFramework/EditorFrameworkLog.h>
#include <EditorFramework/Shell/ShellAppliedEdits.h>
#include <LevelAssets/LevelAsset.generated.h>
#include <LevelAssets/LevelAsset.h>
#include <Object/ObjectRegistry.h>
#include <Platform/File.h>

// 저장하지 않은 에셋 변경을 화면에 보이기다(Docs/Design/RocksStrata 50.3절).
namespace rocks::editor {

namespace {

// 저장하지 않은 편집본을 두는 폴더 이름이다(Saved 아래).
constexpr StringView UnsavedEditsDirectoryName = "EditorPreview";

} // namespace

ShellUnsavedEdits::ShellUnsavedEdits(Allocator& allocator, EditorPackageSet& packages,
                                     platform::FileSystem& files, StringView savedDirectory,
                                     ShellUnsavedEditsHost& host) noexcept
    : allocator_(allocator), packages_(packages), files_(files), savedDirectory_(savedDirectory),
      host_(host), directory_(allocator), edits_(allocator), held_(allocator),
      shownWhileEditing_(allocator), retired_(allocator), refresh_(allocator) {
}

ShellUnsavedEdits::~ShellUnsavedEdits() noexcept {
    while (!held_.IsEmpty()) {
        Release(held_[held_.Size() - 1].asset);
    }

    for (const Edit& edit : edits_) {
        if (!edit.path.View().IsEmpty()) {
            (void)host_.UseSaved(edit.asset);
        }
    }

    for (const Edit& edit : edits_) {
        if (!edit.path.View().IsEmpty() && !host_.IsReading(edit.path.View())) {
            DeleteFile(edit.path.View());
        }
    }

    DeleteUnread();
}

void ShellUnsavedEdits::Start() noexcept {
    if (started_) {
        return;
    }

    Result<void> ready = directory_.TryAssign(savedDirectory_);
    if (ready) {
        ready = directory_.TryAppend("/");
    }

    if (ready) {
        ready = directory_.TryAppend(UnsavedEditsDirectoryName);
    }

    Array<String> left(allocator_);
    bool exists = false;
    if (ready) {
        ready = ListDirectoryFiles(files_, directory_.View(), EditorPackageExtension, left, exists);
    }

    if (!ready) {
        Log::Error(LogEditorFramework,
                   "Unsaved asset changes will not show in the viewport until they are saved "
                   "({Error})",
                   ErrorCodeName(ready.Error()));
        return;
    }

    for (const String& path : left) {
        DeleteFile(path.View());
    }

    started_ = true;
}

usize ShellUnsavedEdits::FindEdit(AssetId asset) const noexcept {
    usize at = 0;
    while (at < edits_.Size() && !(edits_[at].asset == asset)) {
        ++at;
    }

    return at;
}

uint64 ShellUnsavedEdits::VersionOf(AssetId asset) const noexcept {
    const usize at = FindEdit(asset);
    if (at < edits_.Size() && edits_[at].version != 0) {
        return edits_[at].version;
    }

    for (const AssetId& returning : refresh_) {
        if (returning == asset) {
            return ReturningVersion;
        }
    }

    return 0;
}

Result<void> ShellUnsavedEdits::SetShownWhileEditing(AssetId asset, bool isShown) noexcept {
    for (usize at = 0; at < shownWhileEditing_.Size(); ++at) {
        if (shownWhileEditing_[at] == asset) {
            if (!isShown) {
                (void)shownWhileEditing_.TryRemoveAt(at);
            }

            return Result<void>::Success();
        }
    }

    return isShown ? shownWhileEditing_.TryPushBack(asset) : Result<void>::Success();
}

bool ShellUnsavedEdits::WaitsForEdit(AssetId asset) const noexcept {
    return host_.IsEditing() && !shownWhileEditing_.Contains(asset);
}

AssetShownState ShellUnsavedEdits::ShownState(AssetId asset) const noexcept {
    const EditorPackageInfo* const package = packages_.Find(asset);
    if (!started_ || package == nullptr) {
        return AssetShownState::SavedOnly;
    }

    const usize at = FindEdit(asset);
    const bool hasCopy = at < edits_.Size() && !edits_[at].path.View().IsEmpty();
    if (hasCopy) {
        const Edit& edit = edits_[at];
        // dirty가 아니면 곧 저장된 모습으로 돌아간다. 맞추지 않은 사본은 고치기가 끝나면 다시 쓴다.
        if (!edit.isCurrent || edit.isUnprepared || edit.package != package->package ||
            edit.generation != package->generation || (!package->dirty && !IsFrozen(*package))) {
            return AssetShownState::Outdated;
        }
    } else if (package->dirty) {
        // 첫 편집본을 쓰지 못했으면 다음 변경까지 저장된 모습이다.
        const bool isRefused = at < edits_.Size() && edits_[at].package == package->package &&
                               edits_[at].generation == package->generation;
        return isRefused || !CanCopy(*package) ? AssetShownState::SavedOnly
                                               : AssetShownState::Outdated;
    } else if (!host_.HasShownSaved(asset, package->fingerprint)) {
        // 방금 저장한 파일을 viewport에 아직 알리지 못했다.
        return AssetShownState::Outdated;
    }

    // 이 에셋의 새 모습만 따로 셀 수 없다(50.3절). 남은 일이 모두 끝나야 화면에 나온 것이다.
    return refresh_.IsEmpty() && !host_.IsUpdating() ? AssetShownState::Current
                                                     : AssetShownState::Outdated;
}

bool ShellUnsavedEdits::IsShowable(const EditorPackageInfo& package) const noexcept {
    return package.dirty && CanCopy(package);
}

UnshownEditsReason
ShellUnsavedEdits::CopyProblemOf(const EditorPackageInfo& package) const noexcept {
    // 원천 색인에 파일이 없거나(새 패키지·사라진 파일) 저장할 수 없는 패키지는 사본도 쓸 수 없다.
    if (package.unsaved || package.missing) {
        return UnshownEditsReason::NoFile;
    }

    if (package.readOnly || package.writeProtected) {
        return UnshownEditsReason::ReadOnly;
    }

    return packages_.FirstUnresolved(package) == nullptr ? UnshownEditsReason::None
                                                         : UnshownEditsReason::MissingReference;
}

UnshownEditsReason ShellUnsavedEdits::WhyUnshown(AssetId asset) const noexcept {
    const EditorPackageInfo* package = packages_.Find(asset);
    return package != nullptr && package->dirty ? CopyProblemOf(*package)
                                                : UnshownEditsReason::None;
}

bool ShellUnsavedEdits::CanCopy(const EditorPackageInfo& package) const noexcept {
    if (CopyProblemOf(package) != UnshownEditsReason::None) {
        return false;
    }

    ObjectRegistry& registry = packages_.Registry();
    const ObjectAccessContext access = packages_.Access();
    auto representative = registry.FindChild(access, package.package, "");
    if (!representative) {
        return false;
    }

    // 레벨은 쿠킹한 패키지가 아니라 편집 World로 보인다.
    return !registry.Resolve<LevelAsset>(access, representative.Value());
}

bool ShellUnsavedEdits::NeedsCopy(const EditorPackageInfo& package) const noexcept {
    if (IsFrozen(package)) {
        return false;
    }

    const usize at = FindEdit(package.id);
    if (at < edits_.Size()) {
        const Edit& edit = edits_[at];
        const bool isWritten =
            edit.package == package.package && edit.generation == package.generation;
        if (isWritten && (!edit.isUnprepared || host_.IsEditing())) {
            return false;
        }

        // 앞의 편집본이 나온 다음 마지막 상태를 보낸다(STD319).
        if (!edit.path.View().IsEmpty() && host_.IsUpdating()) {
            return false;
        }
    }

    return IsShowable(package);
}

void ShellUnsavedEdits::Tick() noexcept {
    if (!started_) {
        return;
    }

    // 되돌린 재임포트의 출력이 지금 쓰이는지를 맞춘다. 실패하면 모두 dirty라 편집본이 남는다.
    (void)packages_.SyncReferences();
    DeleteUnread();
    DropFinished();
    WriteChanged();
    WritePreviews();
    SendRefresh();
}

bool ShellUnsavedEdits::IsEditing() const noexcept {
    return started_ && host_.IsEditing();
}

bool ShellUnsavedEdits::IsUpdating() const noexcept {
    if (!refresh_.IsEmpty() || host_.IsUpdating()) {
        return true;
    }

    for (const Held& held : held_) {
        if (OwesPreview(held)) {
            return true;
        }
    }

    return false;
}

bool ShellUnsavedEdits::HasPendingWork() const noexcept {
    if (!started_) {
        return false;
    }

    if (!refresh_.IsEmpty()) {
        return true;
    }

    // 저장된 모습으로 돌릴 것은 고치는 도중에도 한다.
    for (const Edit& edit : edits_) {
        const EditorPackageInfo* package = packages_.Find(edit.asset);
        if (package == nullptr || (!package->dirty && !IsFrozen(*package))) {
            return true;
        }
    }

    for (usize at = 0; at < packages_.Count(); ++at) {
        const EditorPackageInfo& package = packages_.At(at);
        if (package.dirty && !WaitsForEdit(package.id) && NeedsCopy(package)) {
            return true;
        }
    }

    for (const Held& held : held_) {
        if (!WaitsForEdit(held.asset) && NeedsPreview(held)) {
            return true;
        }
    }

    return false;
}

void ShellUnsavedEdits::DropFinished() noexcept {
    for (usize at = edits_.Size(); at > 0; --at) {
        const Edit& edit = edits_[at - 1];
        const EditorPackageInfo* package = packages_.Find(edit.asset);
        if (package != nullptr && (package->dirty || IsFrozen(*package))) {
            continue;
        }

        const AssetId asset = edit.asset;
        if (auto dropped = ReturnToSaved(at - 1); !dropped) {
            if (dropped.Error() != reportedDrop_) {
                reportedDrop_ = dropped.Error();
                Log::Error(LogEditorFramework,
                           "The saved version of {Asset} could not be shown again ({Error}); this "
                           "is tried again next frame",
                           asset, ErrorCodeName(dropped.Error()));
            }

            continue;
        }

        reportedDrop_ = ErrorCode::None;
    }
}

Result<void> ShellUnsavedEdits::ReturnToSaved(usize at) noexcept {
    const AssetId asset = edits_[at].asset;
    const bool wasShown = !edits_[at].path.View().IsEmpty();
    if (auto reserved = refresh_.TryEnsureCapacity(refresh_.Size() + 1); !reserved) {
        return reserved;
    }

    if (auto dropped = DropEdit(at); !dropped) {
        return dropped;
    }

    if (wasShown) {
        // 자리는 위에서 잡았다.
        (void)refresh_.TryPushBack(asset);
    }

    return Result<void>::Success();
}

Result<void> ShellUnsavedEdits::DropEdit(usize at) noexcept {
    if (!edits_[at].path.View().IsEmpty()) {
        if (auto reserved = retired_.TryEnsureCapacity(retired_.Size() + 1); !reserved) {
            return reserved;
        }

        if (auto saved = host_.UseSaved(edits_[at].asset); !saved) {
            return saved;
        }

        // 자리는 위에서 잡았다.
        (void)retired_.TryPushBack(Move(edits_[at].path));
    }

    (void)edits_.TryRemoveAt(at);
    ++revision_;
    return Result<void>::Success();
}

void ShellUnsavedEdits::ForgetSaved(Span<const AssetId> changed) noexcept {
    for (const AssetId& asset : changed) {
        const usize at = FindEdit(asset);
        const EditorPackageInfo* package = packages_.Find(asset);
        if (at == edits_.Size() || (package != nullptr && package->dirty)) {
            continue;
        }

        // 떼지 못하면 다음 Tick이 다시 떼고 따로 알린다.
        (void)DropEdit(at);
    }
}

void ShellUnsavedEdits::WriteChanged() noexcept {
    for (usize at = 0; at < packages_.Count(); ++at) {
        const EditorPackageInfo& package = packages_.At(at);
        if (!package.dirty || WaitsForEdit(package.id) || !NeedsCopy(package)) {
            continue;
        }

        const AssetId asset = package.id;
        usize edit = 0;
        if (auto added = FindOrAddEdit(asset, edit); !added) {
            // 항목이 없으면 세대를 적을 곳도 없다 — 다음 Tick이 다시 하고 로그는 한 번만 남긴다.
            if (added.Error() != reportedAdd_) {
                reportedAdd_ = added.Error();
                Log::Warning(LogEditorFramework,
                             "The unsaved changes of {Asset} could not be shown ({Error}); this is "
                             "tried again next frame",
                             asset, ErrorCodeName(added.Error()));
            }

            continue;
        }

        reportedAdd_ = ErrorCode::None;
        if (auto written = WriteCopyOf(asset, edits_[edit], nullptr); !written) {
            Log::Warning(LogEditorFramework,
                         "The unsaved changes of {Asset} could not be shown ({Error}); the next "
                         "change tries again",
                         asset, ErrorCodeName(written.Error()));
        }
    }
}

Result<void> ShellUnsavedEdits::FindOrAddEdit(AssetId asset, usize& out) noexcept {
    out = FindEdit(asset);
    if (out < edits_.Size()) {
        return Result<void>::Success();
    }

    Edit added(allocator_);
    added.asset = asset;
    return edits_.TryPushBack(Move(added));
}

Result<void> ShellUnsavedEdits::WriteCopyOf(AssetId asset, Edit& edit, Held* held) noexcept {
    const EditorPackageInfo* package = packages_.Find(asset);
    // 연 뒤로 바뀐 적이 없으면 파일 그대로라 맞출 것이 없다. undo로 깨끗해진 패키지는 맞춘다:
    // 맞춘 값은 실행 취소에 들지 않아 앞의 편집에 맞춘 채로 남아 있다.
    const bool isUntouched =
        package != nullptr && !package->dirty && package->generation == package->openGeneration;
    // 열린 Transaction 안에서는 맞출 수 없다. 끝난 뒤의 사본이 맞춘다.
    const bool isEditing = host_.IsEditing();
    const Result<void> prepared =
        isUntouched || isEditing ? Result<void>::Success() : Prepare(asset);
    package = packages_.Find(asset);
    if (package == nullptr) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    // 실패해도 이 세대는 다시 하지 않는다.
    edit.package = package->package;
    edit.generation = package->generation;
    edit.isUnprepared = isEditing;
    edit.isCurrent = false;
    if (!prepared) {
        return Result<void>::Failure(prepared.Error());
    }

    return ReplaceCopy(asset, edit, held);
}

Result<void> ShellUnsavedEdits::ReplaceCopy(AssetId asset, Edit& edit, const Held* held) noexcept {
    StringBuilder name(allocator_);
    if (auto made = name.TryAppendFormat("{}/{}.{}{}", directory_.View(), edit.asset, nextNumber_,
                                         EditorPackageExtension);
        !made) {
        return Result<void>::Failure(made.Error());
    }

    const uint64 version = nextNumber_++;
    String path(allocator_);
    if (auto kept = path.TryAssign(name.View()); !kept) {
        return kept;
    }

    // 원천이 새 사본으로 옮긴 뒤에는 실패하지 않게 자리를 먼저 잡는다.
    if (auto reserved = retired_.TryEnsureCapacity(retired_.Size() + 1); !reserved) {
        return reserved;
    }

    if (auto reserved = refresh_.TryEnsureCapacity(refresh_.Size() + 1); !reserved) {
        return reserved;
    }

    Result<void> copied = Result<void>::Success();
    if (held == nullptr) {
        copied = packages_.WriteCopy(asset, path.View());
    } else if (const AssetPreviewWriter& writer =
                   &edit == &held->base ? held->baseWriter : held->writer;
               writer.IsBound()) {
        copied = writer.Execute(packages_, asset, edit.asset, path.View());
    } else {
        copied = packages_.WriteAliasCopy(asset, edit.asset, path.View());
    }

    if (!copied) {
        return copied;
    }

    if (auto used = held != nullptr
                        ? host_.UsePreviewCopy(edit.asset, asset, path.View(), held->use)
                        : host_.UseCopy(asset, path.View());
        !used) {
        DeleteFile(path.View());
        return used;
    }

    if (!edit.path.View().IsEmpty()) {
        (void)retired_.TryPushBack(Move(edit.path));
    }

    edit.path = Move(path);
    edit.version = version;
    edit.isCurrent = true;
    ++revision_;
    (void)refresh_.TryPushBack(edit.asset);
    return Result<void>::Success();
}

void ShellUnsavedEdits::SendRefresh() noexcept {
    if (refresh_.IsEmpty()) {
        return;
    }

    if (auto sent = host_.Refresh(refresh_.View()); !sent) {
        if (sent.Error() != reportedRefresh_) {
            reportedRefresh_ = sent.Error();
            Log::Error(LogEditorFramework,
                       "{Count} edited assets could not be updated in the viewport ({Error}); "
                       "this is tried again next frame",
                       static_cast<uint64>(refresh_.Size()), ErrorCodeName(sent.Error()));
        }

        return;
    }

    reportedRefresh_ = ErrorCode::None;
    refresh_.Clear();
    ++revision_;
}

void ShellUnsavedEdits::DeleteUnread() noexcept {
    for (usize at = retired_.Size(); at > 0; --at) {
        const StringView path = retired_[at - 1].View();
        if (host_.IsReading(path)) {
            continue;
        }

        DeleteFile(path);
        (void)retired_.TryRemoveAt(at - 1);
    }
}

void ShellUnsavedEdits::DeleteFile(StringView path) noexcept {
    const platform::FileStatus deleted = files_.Delete(path.Data(), path.ByteCount());
    if (!deleted && FileErrorCode(deleted) != ErrorCode::NotFound) {
        Log::Warning(LogEditorFramework,
                     "The preview copy {Path} could not be deleted ({Error}); the next editor "
                     "start deletes it",
                     path, ErrorCodeName(FileErrorCode(deleted)));
    }
}

} // namespace rocks::editor
