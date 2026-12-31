#include "ImportStateStep.h"

#include <Core/Diagnostics/Log.h>
#include <EditorBackend/EditorBackendLog.h>

namespace rocks::editor {

ImportStateStep::ImportStateStep(Allocator& allocator, EditorPackageSet& set) noexcept
    : set_(set), changes_(allocator), spare_(allocator), newOutputs_(allocator),
      propagated_(allocator), edited_(allocator), withdrawn_(allocator), allocator_(allocator) {
}

void ImportStateStep::Assign(AssetReimportOpenResult& result) noexcept {
    changes_ = rocks::Move(result.states);
    newOutputs_ = rocks::Move(result.newOutputs);
    propagated_ = rocks::Move(result.propagated);
    edited_ = rocks::Move(result.imported.edited);
    redoSide_ = false;
}

void ImportStateStep::Revert() noexcept {
    for (AssetImportStateChange& change : changes_) {
        if (auto set = set_.SetImportState(change.id, rocks::Move(change.before)); !set) {
            Log::Error(LogEditorBackend,
                       "The import state of {Asset} could not be restored after a failed reimport "
                       "({Error})",
                       change.id, ErrorCodeName(set.Error()));
        }
    }

    changes_.Clear();
}

Result<void> ImportStateStep::CheckApply() const noexcept {
    return Result<void>::Success();
}

Result<void> ImportStateStep::Prepare() noexcept {
    spare_.Clear();
    if (auto reserved = spare_.TryReserve(changes_.Size()); !reserved) {
        return reserved;
    }

    for (const AssetImportStateChange& change : changes_) {
        AssetImportStateChange copy(allocator_);
        copy.id = change.id;
        Result<void> copied = copy.before.TryAssign(change.before);
        if (copied) {
            copied = copy.after.TryAssign(change.after);
        }

        if (!copied) {
            spare_.Clear();
            return copied;
        }

        (void)spare_.TryPushBack(rocks::Move(copy));
    }

    if (auto chosen = ChooseWithdrawn(); !chosen) {
        spare_.Clear();
        return chosen;
    }

    return Result<void>::Success();
}

bool ImportStateStep::IsOwn(AssetId id) const noexcept {
    for (const AssetImportStateChange& change : changes_) {
        if (change.id == id) {
            return true;
        }
    }

    for (const AssetImportOutput& each : edited_) {
        if (each.id == id) {
            return true;
        }
    }

    return newOutputs_.Contains(id) || propagated_.Contains(id);
}

Result<void> ImportStateStep::ChooseWithdrawn() noexcept {
    withdrawn_.Clear();
    if (redoSide_ || newOutputs_.IsEmpty()) {
        return Result<void>::Success();
    }

    if (auto reserved = withdrawn_.TryReserve(newOutputs_.Size()); !reserved) {
        return reserved;
    }

    Array<AssetId> referencers(allocator_);
    for (const AssetId id : newOutputs_) {
        const EditorPackageInfo* info = set_.Find(id);
        if (info == nullptr || !info->unsaved) {
            continue;
        }

        if (auto listed = set_.Referencers(id, referencers); !listed) {
            return listed;
        }

        bool isUsed = false;
        for (const AssetId each : referencers) {
            isUsed = isUsed || !IsOwn(each);
        }

        if (!isUsed) {
            (void)withdrawn_.TryPushBack(id);
        }
    }

    return Result<void>::Success();
}

Result<void> ImportStateStep::Apply(bool toRedoSide) noexcept {
    changed_ = 0;
    if (redoSide_ == toRedoSide) {
        spare_.Clear();
        return Result<void>::Success();
    }

    // 하나라도 닫혔으면 아무것도 바꾸지 않는다(닫기가 기록부를 비우므로 보통은 없다).
    for (const AssetImportStateChange& change : spare_) {
        if (set_.Find(change.id) == nullptr) {
            spare_.Clear();
            return Result<void>::Failure(ErrorCode::NotFound);
        }
    }

    for (AssetImportStateChange& change : spare_) {
        (void)set_.SetImportState(change.id,
                                  rocks::Move(toRedoSide ? change.before : change.after));
        ++changed_;
    }

    // 기록부가 패키지의 dirty를 정한 뒤에 부른다. 그래서 여기서 정한 것이 남는다.
    if (toRedoSide) {
        for (const AssetId id : withdrawn_) {
            (void)set_.WithdrawUnsaved(id);
        }
    } else {
        for (const AssetId id : newOutputs_) {
            if (const EditorPackageInfo* info = set_.Find(id); info != nullptr && info->unsaved) {
                (void)set_.MarkDirty(id);
            }
        }
    }

    withdrawn_.Clear();
    spare_.Clear();
    redoSide_ = toRedoSide;
    return Result<void>::Success();
}

usize ImportStateStep::AppendChanged(Array<ObjectHandle>&, Array<ObjectHandle>&) const noexcept {
    return changed_;
}

bool ImportStateStep::Covers(ObjectHandle) const noexcept {
    return false;
}

void ImportStateStep::VisitPackageAnchors(PackageAnchorVisitor& visitor) const noexcept {
    for (const AssetImportStateChange& change : changes_) {
        if (const EditorPackageInfo* info = set_.Find(change.id); info != nullptr) {
            visitor.Visit(info->package);
        }
    }
}

bool ImportStateStep::TouchesObjects() const noexcept {
    return false;
}

Result<bool> ImportStateStep::RemapObjects(const ObjectRemapTable&) noexcept {
    return Result<bool>::Success(false);
}

usize ImportStateStep::BoxCount() const noexcept {
    return changes_.Size();
}

} // namespace rocks::editor
