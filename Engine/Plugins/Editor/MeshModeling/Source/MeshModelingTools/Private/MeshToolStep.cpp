#include "MeshToolStep.h"

#include <Core/Move.h>
#include <MeshModelingTools/MeshToolSession.h>

namespace rocks::editor::detail {

MeshToolStep::MeshToolStep(MeshToolSession& session, UniquePtr<MeshToolChange>&& change) noexcept
    : session_(&session), change_(Move(change)), isStart_(change_ == nullptr) {
}

Result<void> MeshToolStep::Apply(bool toRedoSide) noexcept {
    changed_ = false;
    if (session_ == nullptr || redoSide_ == toRedoSide) {
        return Result<void>::Success();
    }

    if (isStart_) {
        session_->SetStartUndone(toRedoSide);
    } else if (auto applied = toRedoSide ? change_->Revert() : change_->Apply(); !applied) {
        return applied;
    }

    redoSide_ = toRedoSide;
    changed_ = true;
    return Result<void>::Success();
}

usize MeshToolStep::AppendChanged(Array<ObjectHandle>& revived,
                                  Array<ObjectHandle>& removed) const noexcept {
    (void)revived;
    (void)removed;
    return changed_ ? 1 : 0;
}

bool MeshToolStep::Covers(ObjectHandle handle) const noexcept {
    (void)handle;
    return false;
}

bool MeshToolStep::DetachFrom(const void* owner) noexcept {
    if (session_ == nullptr || static_cast<const MeshToolSession*>(session_) != owner) {
        return false;
    }

    session_ = nullptr;
    changed_ = false;
    change_.Reset();
    return true;
}

Result<bool> MeshToolStep::RemapObjects(const ObjectRemapTable& table) noexcept {
    (void)table;
    return Result<bool>::Success(false);
}

usize MeshToolStep::SnapshotBytes() const noexcept {
    return change_ != nullptr ? change_->ByteSize() : 0;
}

UniquePtr<MeshToolChange> MeshToolStep::TakeChange() noexcept {
    return Move(change_);
}

} // namespace rocks::editor::detail
