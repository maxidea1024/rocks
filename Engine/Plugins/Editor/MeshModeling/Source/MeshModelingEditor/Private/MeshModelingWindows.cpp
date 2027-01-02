#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "MeshModelingWindows.h"

#include "SkeletalMeshModelingLink.h"

namespace rocks::editor {

Result<void> MeshModelingWindows::Add(const ui::DockManager& docks,
                                      const SharedPtr<SkeletalMeshModelingLink>& link) noexcept {
    return windows_.TryPushBack(Window{.docks = &docks, .link = link});
}

void MeshModelingWindows::Remove(const SkeletalMeshModelingLink& link) noexcept {
    for (usize index = 0; index < windows_.Size(); ++index) {
        if (windows_[index].link.Get() == &link) {
            (void)windows_.TryRemoveAt(index);
            return;
        }
    }
}

SharedPtr<SkeletalMeshModelingLink>
MeshModelingWindows::Find(const ui::DockManager* docks) const noexcept {
    for (const Window& window : windows_) {
        if (docks != nullptr && window.docks == docks) {
            return window.link;
        }
    }

    return {};
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
