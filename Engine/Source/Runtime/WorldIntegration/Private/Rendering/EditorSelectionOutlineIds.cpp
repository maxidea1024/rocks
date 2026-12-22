#include <WorldIntegration/Rendering/EditorSelectionOutlineIds.h>

namespace rocks {

Result<uint32> EditorSelectionOutlineIds::Acquire(ObjectHandle group) noexcept {
    if (Group* found = groups_.Find(group); found != nullptr) {
        ++found->users;
        return Result<uint32>::Success(found->outline);
    }

    uint32 best = 0;
    for (uint32 outline = 1; outline < render::RenderInstanceEditorOutlineCount; ++outline) {
        if (groupsOf_[outline] < groupsOf_[best]) {
            best = outline;
        }
    }

    if (auto added = groups_.InsertOrAssign(group, Group{best, 1}); !added) {
        return Result<uint32>::Failure(added.Error());
    }

    ++groupsOf_[best];
    return Result<uint32>::Success(best);
}

void EditorSelectionOutlineIds::Release(ObjectHandle group) noexcept {
    Group* found = groups_.Find(group);
    if (found == nullptr) {
        return;
    }

    if (--found->users == 0) {
        --groupsOf_[found->outline];
        (void)groups_.Erase(group);
    }
}

} // namespace rocks
