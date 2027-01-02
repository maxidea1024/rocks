#include "SkinnedEditMeshStep.h"

#include <MeshModelingTools/SkinnedEditMesh.h>

namespace rocks::editor::detail {

SkinnedEditMeshStep::SkinnedEditMeshStep(SkinnedEditMesh& target, Allocator& allocator,
                                         uint32 countBefore, uint32 countAfter) noexcept
    : target_(&target), allocator_(allocator), mesh_(allocator), base_(allocator),
      countBefore_(countBefore), countAfter_(countAfter) {
}

Result<void> SkinnedEditMeshStep::Capture(const DynamicMesh& meshBefore,
                                          const DynamicMesh& meshAfter,
                                          const DynamicMesh& baseBefore,
                                          const DynamicMesh& baseAfter) noexcept {
    // 한쪽만 바뀌는 기록은 다른 쪽을 견주지 않는다.
    if (&meshBefore != &meshAfter) {
        if (auto captured = mesh_.Capture(meshBefore, meshAfter); !captured) {
            return captured;
        }
    }

    return &baseBefore != &baseAfter ? base_.Capture(baseBefore, baseAfter)
                                     : Result<void>::Success();
}

void SkinnedEditMeshStep::CaptureSource(const ContentHash& before,
                                        const ContentHash& after) noexcept {
    sourceBefore_ = before;
    sourceAfter_ = after;
    changesSource_ = true;
}

bool SkinnedEditMeshStep::KeepsMeshes() const noexcept {
    return mesh_.IsEmpty() && base_.IsEmpty();
}

Result<void> SkinnedEditMeshStep::Apply(bool toRedoSide) noexcept {
    applied_ = false;
    if (target_ == nullptr || redoSide_ == toRedoSide) {
        return Result<void>::Success();
    }

    auto moved = toRedoSide ? mesh_.Revert(target_->mesh_) : mesh_.Apply(target_->mesh_);
    if (!moved) {
        return moved;
    }

    if (auto based = toRedoSide ? base_.Revert(target_->base_) : base_.Apply(target_->base_);
        !based) {
        // 둘은 함께 바뀌어야 한다. 방금 한 것을 거꾸로 하는 일이라 메모리 말고는 실패하지 않는다.
        (void)(toRedoSide ? mesh_.Apply(target_->mesh_) : mesh_.Revert(target_->mesh_));
        return based;
    }

    target_->unapplied_ = toRedoSide ? countBefore_ : countAfter_;
    if (changesSource_) {
        target_->source_ = toRedoSide ? sourceBefore_ : sourceAfter_;
    }

    redoSide_ = toRedoSide;
    applied_ = true;
    target_->NoteChanged();
    return Result<void>::Success();
}

usize SkinnedEditMeshStep::AppendChanged(Array<ObjectHandle>& revived,
                                         Array<ObjectHandle>& removed) const noexcept {
    (void)revived;
    (void)removed;
    return applied_ ? 1 : 0;
}

bool SkinnedEditMeshStep::Covers(ObjectHandle handle) const noexcept {
    (void)handle;
    return false;
}

bool SkinnedEditMeshStep::DetachFrom(const void* owner) noexcept {
    if (target_ == nullptr || static_cast<const SkinnedEditMesh*>(target_) != owner) {
        return false;
    }

    target_ = nullptr;
    applied_ = false;
    mesh_ = MeshChange(allocator_);
    base_ = MeshChange(allocator_);
    return true;
}

Result<bool> SkinnedEditMeshStep::RemapObjects(const ObjectRemapTable& table) noexcept {
    (void)table;
    return Result<bool>::Success(false);
}

usize SkinnedEditMeshStep::SnapshotBytes() const noexcept {
    return mesh_.ByteSize() + base_.ByteSize();
}

} // namespace rocks::editor::detail
