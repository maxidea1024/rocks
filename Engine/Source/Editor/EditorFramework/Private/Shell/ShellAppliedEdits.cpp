#include <EditorFramework/Shell/ShellAppliedEdits.h>

#include "ShellUnsavedEdits.h"

#include <AssetDatabase/EditorPackageSet.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <EditorBackend/AssetEditing/AssetEditing.h>
#include <EditorBackend/Transactions/TransactionHistory.h>
#include <EditorFramework/EditorFrameworkLog.h>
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

Result<void> AppliedEditsHold::SetUse(const AssetCopyUse& use) noexcept {
    return owner_ != nullptr ? owner_->edits_.SetUse(asset_, use)
                             : Result<void>::Failure(ErrorCode::NotReady);
}

bool AppliedEditsHold::IsUpdating() const noexcept {
    return owner_ != nullptr && owner_->edits_.IsUpdating();
}

Result<void> AppliedEditsHold::Apply() noexcept {
    return owner_ != nullptr ? owner_->Apply(asset_) : Result<void>::Failure(ErrorCode::NotReady);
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
    entry.applied = ObjectCapture{};
    EditorPackageSet& packages = editing_.Set();
    const EditorPackageInfo* package = packages.Find(entry.asset);
    if (package == nullptr) {
        return;
    }

    entry.saves = package->saves;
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
                                                 AssetPreviewWriter writer) noexcept {
    using Outcome = Result<AppliedEditsHold>;
    Entry added;
    added.asset = asset;
    if (auto reserved = entries_.TryEnsureCapacity(entries_.Size() + 1); !reserved) {
        return Outcome::Failure(reserved.Error());
    }

    if (auto held = edits_.Hold(asset, preview, live, Move(writer)); !held) {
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

UnshownEditsReason ShellAppliedEdits::WhyUnshown(AssetId asset) const noexcept {
    return edits_.WhyUnshown(asset);
}

Result<void> ShellAppliedEdits::SetShownWhileEditing(AssetId asset, bool isShown) noexcept {
    return edits_.SetShownWhileEditing(asset, isShown);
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

Result<void> ShellAppliedEdits::Apply(AssetId asset) noexcept {
    if (auto shown = edits_.ShowApplied(asset); !shown) {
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
            (void)entries_.TryRemoveAt(at);
            break;
        }
    }

    edits_.Release(asset);
}

} // namespace rocks::editor
