#include "AnimationSlotEdit.h"

#include <Core/Optional.h>

namespace rocks::editor {

namespace animation_slot_edit {

Optional<uint32> FindGroup(const AnimationSlotGroupDraft& draft, uint32 place, Name name) noexcept {
    const Span<const AnimationSlotGroup> groups = draft.Groups();
    return place < groups.Size() && groups[place].name == name ? Optional<uint32>(place)
                                                               : draft.FindGroup(name);
}

Optional<AnimationSlotGroupDraft::Place> FindSlot(const AnimationSlotGroupDraft& draft,
                                                  AnimationSlotGroupDraft::Place place,
                                                  Name name) noexcept {
    const Span<const AnimationSlotGroup> groups = draft.Groups();
    const bool isThere = place.group < groups.Size() &&
                         place.slot < groups[place.group].slots.Size() &&
                         groups[place.group].slots[place.slot] == name;
    return isThere ? Optional<AnimationSlotGroupDraft::Place>(place) : draft.FindSlot(name);
}

template <class T>
Result<void> Done(const Result<T>& result) noexcept {
    return result ? Result<void>::Success() : Result<void>::Failure(result.Error());
}

} // namespace animation_slot_edit

Result<void> AnimationSlotEdit::Apply(AnimationSlotGroupDraft& draft) const noexcept {
    using namespace animation_slot_edit;
    if (kind == AnimationSlotEditKind::AddGroup) {
        return Done(draft.AddGroup(name));
    }

    if (kind == AnimationSlotEditKind::RemoveGroup) {
        const auto group = FindGroup(draft, place.group, item);
        return group ? draft.RemoveGroup(*group) : Result<void>::Failure(ErrorCode::NotFound);
    }

    const bool hasTarget =
        kind == AnimationSlotEditKind::AddSlot || kind == AnimationSlotEditKind::MoveSlot;
    const auto to = hasTarget ? FindGroup(draft, targetPlace, target) : Optional<uint32>();
    if (hasTarget && !to) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    if (kind == AnimationSlotEditKind::AddSlot) {
        return Done(draft.AddSlot(*to, name));
    }

    const auto slot = FindSlot(draft, place, item);
    if (!slot) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    if (kind == AnimationSlotEditKind::MoveSlot) {
        return Done(draft.MoveSlot(slot->group, slot->slot, *to));
    }

    return kind == AnimationSlotEditKind::RenameSlot
               ? draft.RenameSlot(slot->group, slot->slot, name)
               : draft.RemoveSlot(slot->group, slot->slot);
}

} // namespace rocks::editor
