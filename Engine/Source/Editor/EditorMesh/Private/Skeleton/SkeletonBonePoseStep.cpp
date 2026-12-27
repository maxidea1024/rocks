#include "SkeletonBonePoseStep.h"

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

namespace rocks::editor {

Result<void> SkeletonBonePoseStep::Apply(bool toRedoSide) noexcept {
    changed_ = 0;
    if (redoSide_ == toRedoSide) {
        return Result<void>::Success();
    }

    redoSide_ = toRedoSide;
    if (const SharedPtr<SkeletonBonePose> pose = pose_.Lock()) {
        pose->Apply(toRedoSide ? before_ : after_);
        changed_ = 1;
    }

    return Result<void>::Success();
}

usize SkeletonBonePoseStep::AppendChanged(Array<ObjectHandle>& revived,
                                          Array<ObjectHandle>& removed) const noexcept {
    (void)revived;
    (void)removed;
    return changed_;
}

bool SkeletonBonePoseStep::Covers(ObjectHandle handle) const noexcept {
    (void)handle;
    return false;
}

Result<bool> SkeletonBonePoseStep::RemapObjects(const ObjectRemapTable& table) noexcept {
    (void)table;
    return Result<bool>::Success(false);
}

usize SkeletonBonePoseStep::BoxCount() const noexcept {
    return 1 + (before_ ? before_->Size() : 0) + (after_ ? after_->Size() : 0);
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
