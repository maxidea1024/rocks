#include <WorldIntegration/Rendering/EditorSelectionOutlineIds.h>

namespace rocks {

Result<void> EditorSelectionOutlineIds::AddUser(ObjectHandle group) noexcept {
    if (Group* found = groups_.Find(group); found != nullptr) {
        ++found->users;
        return Result<void>::Success();
    }

    if (auto added = groups_.InsertOrAssign(group, Group{Unassigned, 1}); !added) {
        return Result<void>::Failure(added.Error());
    }

    return Result<void>::Success();
}

void EditorSelectionOutlineIds::RemoveUser(ObjectHandle group) noexcept {
    Group* found = groups_.Find(group);
    if (found == nullptr || --found->users != 0) {
        return;
    }

    if (found->outline != Unassigned) {
        --groupsOf_[found->outline];
    }

    (void)groups_.Erase(group);
}

uint32 EditorSelectionOutlineIds::LeastUsed() const noexcept {
    uint32 best = 0;
    for (uint32 outline = 1; outline < render::RenderInstanceEditorOutlineCount; ++outline) {
        if (groupsOf_[outline] < groupsOf_[best]) {
            best = outline;
        }
    }

    return best;
}

void EditorSelectionOutlineIds::Assign() noexcept {
    groups_.ForEach([this](const ObjectHandle&, Group& group) noexcept {
        if (group.outline == Unassigned) {
            group.outline = LeastUsed();
            ++groupsOf_[group.outline];
        }
    });
    groups_.ForEach([this](const ObjectHandle&, Group& group) noexcept {
        if (groupsOf_[group.outline] <= 1) {
            return;
        }

        const uint32 best = LeastUsed();
        if (groupsOf_[best] == 0) {
            --groupsOf_[group.outline];
            group.outline = best;
            ++groupsOf_[best];
        }
    });
}

uint32 EditorSelectionOutlineIds::OutlineOf(ObjectHandle group) const noexcept {
    const Group* found = groups_.Find(group);
    return found != nullptr && found->outline != Unassigned ? found->outline : 0u;
}

} // namespace rocks
