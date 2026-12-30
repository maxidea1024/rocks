#include "CurrentFolderStep.h"

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

namespace rocks::editor::detail {

Result<void> CurrentFolderStep::Apply(bool toRedoSide) noexcept {
    changed_ = 0;
    if (redoSide_ != toRedoSide) {
        document_.AssignCurrentFolder(toRedoSide ? before_ : after_);
        redoSide_ = toRedoSide;
        changed_ = 1;
    }

    return Result<void>::Success();
}

usize CurrentFolderStep::AppendChanged(Array<ObjectHandle>& revived,
                                       Array<ObjectHandle>& removed) const noexcept {
    (void)revived;
    (void)removed;
    return changed_;
}

bool CurrentFolderStep::Covers(ObjectHandle handle) const noexcept {
    (void)handle;
    return false;
}

Result<bool> CurrentFolderStep::RemapObjects(const ObjectRemapTable& table) noexcept {
    (void)table;
    return Result<bool>::Success(false);
}

} // namespace rocks::editor::detail

#endif // ROCKS_WITH_EDITOR_DATA
