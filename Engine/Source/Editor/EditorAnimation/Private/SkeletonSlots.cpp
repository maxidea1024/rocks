#include "SkeletonSlots.h"

#include <Animation/Skeleton.generated.h>
#include <AssetDatabase/EditorPackageSet.h>
#include <Core/Move.h>
#include <Core/Text/NamePool.h>
#include <EditorBackend/AssetEditing/ObjectValue.h>
#include <Object/ObjectRegistry.h>

namespace rocks::editor {

namespace skeleton_slots {

Result<void> Copy(const Skeleton& skeleton, Array<AnimationSlotGroup>& out) noexcept {
    for (const AnimationSlotGroup& group : skeleton.slotGroups) {
        AnimationSlotGroup copied(out.GetAllocator());
        copied.name = group.name;
        auto done = copied.slots.TryAppend(group.slots.View());
        done = done ? out.TryPushBack(Move(copied)) : Move(done);
        if (!done) {
            return done;
        }
    }

    return Result<void>::Success();
}

// 어디에도 없는 기본 슬롯을 기본 그룹에 더한다.
Result<void> AddDefaultSlot(NamePool& names, Array<AnimationSlotGroup>& out) noexcept {
    const auto slot = names.TryIntern(DefaultAnimationSlotName);
    const auto name = names.TryIntern(DefaultAnimationSlotGroupName);
    if (!slot || !name) {
        return Result<void>::Failure(!slot ? slot.Error() : name.Error());
    }

    AnimationSlotGroup* group = nullptr;
    for (AnimationSlotGroup& listed : out) {
        if (listed.slots.Contains(slot.Value())) {
            return Result<void>::Success();
        }

        group = group == nullptr && listed.name == name.Value() ? &listed : group;
    }

    if (group != nullptr) {
        return group->slots.TryInsert(slot.Value(), 0);
    }

    AnimationSlotGroup made(out.GetAllocator());
    made.name = name.Value();
    auto done = made.slots.TryPushBack(slot.Value());
    return done ? out.TryInsert(Move(made), 0) : Move(done);
}

} // namespace skeleton_slots

Result<void> ReadSkeletonSlots(EditorPackageSet& packages, ObjectHandle skeleton,
                               Array<AnimationSlotGroup>& out) noexcept {
    out.Clear();
    NamePool* const names = packages.Registry().Names();
    if (names == nullptr) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    auto read = ReadObject<Skeleton>(
        packages.Registry(), packages.Access(), skeleton,
        [&out](const Skeleton& value) noexcept { return skeleton_slots::Copy(value, out); });
    read = read ? skeleton_slots::AddDefaultSlot(*names, out) : Move(read);
    if (!read) {
        out.Clear();
    }

    return read;
}

} // namespace rocks::editor
