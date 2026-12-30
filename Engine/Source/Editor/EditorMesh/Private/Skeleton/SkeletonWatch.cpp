#include "SkeletonWatch.h"

#include <AssetRuntime/Package.generated.h>
#include <AssetRuntime/Package.h>
#include <EditorBackend/RegistryEditing.h>
#include <Object/ObjectRegistry.h>

namespace rocks::editor {

SkeletonWatch::~SkeletonWatch() noexcept {
    Stop();
}

Result<void> SkeletonWatch::Start(RegistryEditing& editing, Delegate<void()>&& changed) noexcept {
    if (editing_ != nullptr) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    if (auto observing = editing.Observers().Add(*this); !observing) {
        return observing;
    }

    if (auto listening = editing.History().AddListener(*this); !listening) {
        editing.Observers().Remove(*this);
        return listening;
    }

    editing_ = &editing;
    changed_ = Move(changed);
    return Result<void>::Success();
}

void SkeletonWatch::Stop() noexcept {
    if (editing_ == nullptr) {
        return;
    }

    editing_->History().RemoveListener(*this);
    editing_->Observers().Remove(*this);
    editing_ = nullptr;
    changed_.Unbind();
    object_ = {};
    package_ = {};
    deferred_ = false;
}

void SkeletonWatch::SetTarget(ObjectHandle object) noexcept {
    object_ = object;
    package_ = {};
    if (editing_ == nullptr || object.IsNull()) {
        return;
    }

    ObjectRegistry& registry = editing_->History().Registry();
    const ObjectAccessContext& access = editing_->History().Access();
    const auto outermost = registry.GetOutermost(access, object);
    if (!outermost) {
        return;
    }

    if (auto package = registry.Resolve<Package>(access, outermost.Value()); package) {
        if (const auto value = package.Value().Get(); value) {
            package_ = value.Value()->Id();
        }
    }
}

void SkeletonWatch::OnBeforeEdit(const EditBatch& batch) noexcept {
    (void)batch;
}

void SkeletonWatch::OnAfterEdit(const EditBatch& batch) noexcept {
    for (const EditObjectResult& result : batch.results) {
        if (result.changed && result.object == object_) {
            changed_.ExecuteIfBound();
            return;
        }
    }
}

void SkeletonWatch::OnEditCancelled(const EditBatch& batch) noexcept {
    for (const ObjectHandle object : batch.objects) {
        if (object == object_) {
            changed_.ExecuteIfBound();
            return;
        }
    }
}

void SkeletonWatch::OnUndoApplied(const EditBatch& batch) noexcept {
    for (const EditObjectResult& result : batch.results) {
        if (result.write == EditWriteState::NotWritten || !(result.object == object_)) {
            continue;
        }

        // 교체 구간 안에서는 아직 잇지 않은 handle을 볼 수 있다(EditDocument와 같은 규칙).
        if (editing_->History().IsReplacingObjects()) {
            deferred_ = true;
        } else {
            changed_.ExecuteIfBound();
        }

        return;
    }
}

void SkeletonWatch::OnTransactionEvent(const TransactionEvent& event) noexcept {
    const bool wasDeferred = deferred_ && !editing_->History().IsReplacingObjects();
    if (wasDeferred) {
        deferred_ = false;
    }

    if (wasDeferred || Concerns(event)) {
        changed_.ExecuteIfBound();
    }
}

bool SkeletonWatch::Concerns(const TransactionEvent& event) const noexcept {
    if (!event.contentChanged || object_.IsNull()) {
        return false;
    }

    for (const AssetId package : event.packages) {
        if (package == package_) {
            return true;
        }
    }

    // 비어 있으면 어느 패키지인지 모른다.
    return event.packages.IsEmpty();
}

} // namespace rocks::editor
