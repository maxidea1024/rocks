#include <EditorFramework/Shell/ShellAppliedEdits.h>

#include "ShellUnsavedEdits.h"

#include <AssetDatabase/EditorPackageSet.h>
#include <AssetRuntime/Package.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <EditorBackend/AssetEditing/AssetEditing.h>
#include <EditorBackend/Transactions/TransactionHistory.h>
#include <EditorFramework/EditorFrameworkLog.h>
#include <Object/ConstructionContext.h>
#include <Object/ObjectRegistry.h>
#include <Platform/Fatal.h>

namespace rocks::editor {

AppliedEditsHold::AppliedEditsHold(AppliedEditsHold&& other) noexcept
    : owner_(other.owner_), asset_(other.asset_) {
    other.owner_ = nullptr;
}

AppliedEditsHold& AppliedEditsHold::operator=(AppliedEditsHold&& other) noexcept {
    if (this != &other) {
        Reset();
        owner_ = other.owner_;
        asset_ = other.asset_;
        other.owner_ = nullptr;
    }

    return *this;
}

AppliedEditsHold::~AppliedEditsHold() noexcept {
    Reset();
}

UnshownEditsReason AppliedEditsHold::WhyNoPreview() const noexcept {
    return owner_ != nullptr ? owner_->edits_.WhyNoPreview(asset_) : UnshownEditsReason::None;
}

bool AppliedEditsHold::HasPreview() const noexcept {
    return owner_ != nullptr && owner_->edits_.HasPreview(asset_);
}

bool AppliedEditsHold::HasUnapplied() const noexcept {
    return owner_ != nullptr && owner_->edits_.HasUnapplied(asset_);
}

void AppliedEditsHold::SetLive(bool live) noexcept {
    if (owner_ != nullptr) {
        owner_->edits_.SetLive(asset_, live);
    }
}

void AppliedEditsHold::UpdateOnRequestOnly() noexcept {
    if (owner_ != nullptr) {
        owner_->edits_.UpdateOnRequestOnly(asset_);
    }
}

Result<void> AppliedEditsHold::SetUse(const AssetCopyUse& use) noexcept {
    return owner_ != nullptr ? owner_->edits_.SetUse(asset_, use)
                             : Result<void>::Failure(ErrorCode::NotReady);
}

void AppliedEditsHold::RenewPreview() noexcept {
    if (owner_ != nullptr) {
        owner_->edits_.RenewPreview(asset_);
    }
}

bool AppliedEditsHold::IsUpdating() const noexcept {
    return owner_ != nullptr && owner_->edits_.IsUpdating();
}

Result<bool> AppliedEditsHold::UpdatePreview(PreviewChange change) noexcept {
    return owner_ != nullptr ? owner_->edits_.UpdatePreview(asset_, change)
                             : Result<bool>::Failure(ErrorCode::NotReady);
}

Result<void> AppliedEditsHold::Apply(ApplyPreview preview) noexcept {
    return owner_ != nullptr ? owner_->Apply(asset_, preview)
                             : Result<void>::Failure(ErrorCode::NotReady);
}

Result<void> AppliedEditsHold::Revert(StringView title) noexcept {
    return owner_ != nullptr ? owner_->Revert(asset_, title)
                             : Result<void>::Failure(ErrorCode::NotReady);
}

void AppliedEditsHold::Reset() noexcept {
    if (owner_ != nullptr) {
        owner_->Release(asset_);
        owner_ = nullptr;
    }
}

ShellAppliedEdits::ShellAppliedEdits(Allocator& allocator, AssetEditing& editing,
                                     ShellUnsavedEdits& edits) noexcept
    : editing_(editing), edits_(edits), entries_(allocator) {
}

ShellAppliedEdits::~ShellAppliedEdits() noexcept {
    if (!entries_.IsEmpty()) {
        platform::Fatal("An asset editor still holds an asset after the shell service ended");
    }
}

ShellAppliedEdits::Entry* ShellAppliedEdits::Find(AssetId asset) noexcept {
    for (Entry& entry : entries_) {
        if (entry.asset == asset) {
            return &entry;
        }
    }

    return nullptr;
}

void ShellAppliedEdits::Capture(Entry& entry) noexcept {
    DropSnapshot(entry);
    entry.applied = ObjectCapture{};
    EditorPackageSet& packages = editing_.Set();
    const EditorPackageInfo* package = packages.Find(entry.asset);
    if (package == nullptr) {
        return;
    }

    entry.saves = package->saves;
    entry.stamp = StampEditorPackage(packages, entry.asset);
    auto object = packages.Registry().FindChild(packages.Access(), package->package, "");
    Result<void> captured = object ? editing_.History().CaptureObject(object.Value(), entry.applied)
                                   : Result<void>::Failure(object.Error());
    if (!captured) {
        Log::Error(LogEditorFramework,
                   "The applied state of {Asset} could not be kept ({Error}); closing its editor "
                   "without applying will keep the changes",
                   entry.asset, ErrorCodeName(captured.Error()));
    }
}

Result<AppliedEditsHold> ShellAppliedEdits::Hold(AssetId asset, AssetId preview, bool live,
                                                 AssetPreviewWriter writer,
                                                 AssetPreviewBase base) noexcept {
    using Outcome = Result<AppliedEditsHold>;
    Entry added;
    added.asset = asset;
    if (auto reserved = entries_.TryEnsureCapacity(entries_.Size() + 1); !reserved) {
        return Outcome::Failure(reserved.Error());
    }

    if (auto held = edits_.Hold(asset, preview, live, Move(writer), Move(base)); !held) {
        return Outcome::Failure(held.Error());
    }

    // 자리는 위에서 잡았다.
    Capture(added);
    (void)entries_.TryPushBack(Move(added));
    return Outcome::Success(AppliedEditsHold(*this, asset));
}

bool ShellAppliedEdits::HasUnapplied(AssetId asset) const noexcept {
    return edits_.HasUnapplied(asset);
}

EditorPackageStamp ShellAppliedEdits::StampApplied(AssetId asset) const noexcept {
    if (HasUnapplied(asset)) {
        for (const Entry& entry : entries_) {
            if (entry.asset == asset) {
                return entry.stamp;
            }
        }
    }

    return StampEditorPackage(editing_.Set(), asset);
}

Result<ObjectHandle> ShellAppliedEdits::OpenApplied(AssetId asset) noexcept {
    using Outcome = Result<ObjectHandle>;
    Entry* entry = Find(asset);
    if (entry == nullptr || !HasUnapplied(asset)) {
        return Outcome::Success(ObjectHandle{});
    }

    if (entry->applied.IsEmpty()) {
        return Outcome::Failure(ErrorCode::NotReady);
    }

    if (entry->snapshot.Handle().IsNull()) {
        if (auto made = MakeSnapshot(*entry); !made) {
            return Outcome::Failure(made.Error());
        }
    }

    return Outcome::Success(entry->snapshot.Handle());
}

Result<void> ShellAppliedEdits::MakeSnapshot(Entry& entry) noexcept {
    EditorPackageSet& packages = editing_.Set();
    ObjectRegistry& registry = packages.Registry();
    const ObjectAccessContext access = packages.Access();
    auto type = registry.AcquireType(access, entry.applied.Object());
    if (!type) {
        return Result<void>::Failure(type.Error());
    }

    ConstructionContext transaction(registry, access);
    auto package = NewPackage(transaction, entry.asset, PackageKind::Editor);
    if (!package) {
        return Result<void>::Failure(package.Error());
    }

    auto object = NewRepresentativeAsset(transaction, package.Value(), type.Value().Schema().id);
    if (!object) {
        return Result<void>::Failure(object.Error());
    }

    auto root = transaction.Commit();
    if (!root) {
        return Result<void>::Failure(root.Error());
    }

    entry.snapshot = Move(root.Value());
    if (auto copied = editing_.History().CopyCapture(entry.applied, object.Value()); !copied) {
        DropSnapshot(entry);
        return copied;
    }

    return Result<void>::Success();
}

void ShellAppliedEdits::DropSnapshot(Entry& entry) noexcept {
    const ObjectHandle package = entry.snapshot.Handle();
    if (package.IsNull()) {
        return;
    }

    if (auto discarded = editing_.Set().DiscardTemporary(package); !discarded) {
        Log::Error(LogEditorFramework,
                   "The temporary copy of the applied state of {Asset} could not be discarded "
                   "({Error})",
                   entry.asset, ErrorCodeName(discarded.Error()));
    }

    entry.snapshot = RootRef<Object>{};
}

UnshownEditsReason ShellAppliedEdits::WhyUnshown(AssetId asset) const noexcept {
    return edits_.WhyUnshown(asset);
}

Result<void> ShellAppliedEdits::SetShownWhileEditing(AssetId asset, bool isShown) noexcept {
    return edits_.SetShownWhileEditing(asset, isShown);
}

AssetShownState ShellAppliedEdits::ShownState(AssetId asset) const noexcept {
    return edits_.ShownState(asset);
}

void ShellAppliedEdits::Tick() noexcept {
    for (Entry& entry : entries_) {
        const EditorPackageInfo* package = editing_.Set().Find(entry.asset);
        if (package == nullptr || package->saves == entry.saves) {
            continue;
        }

        edits_.AcceptCurrent(entry.asset, false);
        Capture(entry);
    }
}

Result<void> ShellAppliedEdits::Apply(AssetId asset, ApplyPreview preview) noexcept {
    if (auto shown = edits_.ShowApplied(asset, preview); !shown) {
        Log::Error(LogEditorFramework, "The changes to {Asset} could not be applied ({Error})",
                   asset, ErrorCodeName(shown.Error()));
        return shown;
    }

    if (Entry* entry = Find(asset)) {
        Capture(*entry);
    }

    return Result<void>::Success();
}

Result<void> ShellAppliedEdits::Revert(AssetId asset, StringView title) noexcept {
    Entry* entry = Find(asset);
    if (entry == nullptr) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    if (!edits_.HasUnapplied(asset)) {
        return Result<void>::Success();
    }

    if (entry->applied.IsEmpty()) {
        Log::Error(LogEditorFramework,
                   "The unapplied changes to {Asset} could not be discarded: the applied state was "
                   "not kept",
                   asset);
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    const Result<TransactionOutcome> restored =
        editing_.History().RestoreObject(entry->applied, title);
    if (!restored) {
        Log::Error(LogEditorFramework,
                   "The unapplied changes to {Asset} could not be discarded ({Error}); the asset "
                   "keeps them",
                   asset, ErrorCodeName(restored.Error()));
        return Result<void>::Failure(restored.Error());
    }

    if (const EditOutcome& written = restored.Value().objects; written.partial != 0) {
        Log::Error(LogEditorFramework,
                   "Some of the unapplied changes to {Asset} could not be discarded ({Error})",
                   asset, ErrorCodeName(written.firstError));
        return Result<void>::Failure(written.firstError != ErrorCode::None
                                         ? written.firstError
                                         : ErrorCode::DependencyFailed);
    }

    // 레벨은 적용한 상태를 이미 보이고 있다.
    edits_.AcceptCurrent(asset, true);
    Capture(*entry);
    return Result<void>::Success();
}

void ShellAppliedEdits::Release(AssetId asset) noexcept {
    for (usize at = 0; at < entries_.Size(); ++at) {
        if (entries_[at].asset == asset) {
            DropSnapshot(entries_[at]);
            (void)entries_.TryRemoveAt(at);
            break;
        }
    }

    edits_.Release(asset);
}

} // namespace rocks::editor
