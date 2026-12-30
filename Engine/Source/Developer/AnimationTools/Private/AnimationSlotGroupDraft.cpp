#include <AnimationTools/AnimationSlotGroupDraft.h>

#include <Core/Move.h>
#include <Core/Text/NamePool.h>

// 슬롯 그룹의 초안이다(Docs/Design/AnimationComposition 13.17.3절).
namespace rocks {

namespace animation_slot_group_draft {

bool IsUsableName(Name name) noexcept {
    return name.IsValid() && name.kind == NameKind::Normal;
}

Result<void> Copy(Span<const AnimationSlotGroup> groups, Array<AnimationSlotGroup>& out) noexcept {
    for (const AnimationSlotGroup& group : groups) {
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

} // namespace animation_slot_group_draft

AnimationSlotGroupDraft::AnimationSlotGroupDraft(Allocator& allocator) noexcept
    : groups_(allocator) {
}

// ---- 읽기와 쓰기 ----

Result<void> AnimationSlotGroupDraft::Read(Span<const AnimationSlotGroup> groups,
                                           NamePool& names) noexcept {
    const auto group = names.TryIntern(DefaultAnimationSlotGroupName);
    const auto slot = names.TryIntern(DefaultAnimationSlotName);
    if (!group || !slot) {
        return Result<void>::Failure(!group ? group.Error() : slot.Error());
    }

    AnimationSlotGroupDraft next(groups_.GetAllocator());
    next.defaultGroup_ = group.Value();
    next.defaultSlot_ = slot.Value();
    auto done = animation_slot_group_draft::Copy(groups, next.groups_);
    done = done ? next.AddDefaults() : Move(done);
    if (done) {
        *this = Move(next);
    }

    return done;
}

Result<void> AnimationSlotGroupDraft::CopyFrom(const AnimationSlotGroupDraft& other) noexcept {
    AnimationSlotGroupDraft next(groups_.GetAllocator());
    next.defaultGroup_ = other.defaultGroup_;
    next.defaultSlot_ = other.defaultSlot_;
    auto done = animation_slot_group_draft::Copy(other.groups_.View(), next.groups_);
    if (done) {
        *this = Move(next);
    }

    return done;
}

Result<void> AnimationSlotGroupDraft::CopyTo(Array<AnimationSlotGroup>& out) const noexcept {
    Array<AnimationSlotGroup> copied(out.GetAllocator());
    auto done = animation_slot_group_draft::Copy(groups_.View(), copied);
    if (done) {
        out = Move(copied);
    }

    return done;
}

Result<void> AnimationSlotGroupDraft::AddDefaults() noexcept {
    Optional<uint32> group = FindGroup(defaultGroup_);
    if (!group) {
        AnimationSlotGroup made(groups_.GetAllocator());
        made.name = defaultGroup_;
        if (auto added = groups_.TryInsert(Move(made), 0); !added) {
            return added;
        }

        group = 0u;
    }

    return FindSlot(defaultSlot_) ? Result<void>::Success()
                                  : groups_[*group].slots.TryInsert(defaultSlot_, 0);
}

// ---- 찾기 ----

Optional<uint32> AnimationSlotGroupDraft::FindGroup(Name name) const noexcept {
    for (uint32 group = 0; group < groups_.Size(); ++group) {
        if (groups_[group].name == name) {
            return Optional<uint32>(group);
        }
    }

    return {};
}

Optional<AnimationSlotGroupDraft::Place>
AnimationSlotGroupDraft::FindSlot(Name name) const noexcept {
    for (uint32 group = 0; group < groups_.Size(); ++group) {
        const Array<Name>& slots = groups_[group].slots;
        for (uint32 slot = 0; slot < slots.Size(); ++slot) {
            if (slots[slot] == name) {
                return Optional<Place>(Place{group, slot});
            }
        }
    }

    return {};
}

bool AnimationSlotGroupDraft::HasSlotAt(uint32 group, uint32 slot) const noexcept {
    return group < groups_.Size() && slot < groups_[group].slots.Size();
}

Result<void> AnimationSlotGroupDraft::CheckNewName(Name name) const noexcept {
    if (!animation_slot_group_draft::IsUsableName(name)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    return FindGroup(name) || FindSlot(name) ? Result<void>::Failure(ErrorCode::AlreadyExists)
                                             : Result<void>::Success();
}

bool AnimationSlotGroupDraft::CanRenameSlot(uint32 group, uint32 slot) const noexcept {
    return HasSlotAt(group, slot) && !(groups_[group].slots[slot] == defaultSlot_);
}

bool AnimationSlotGroupDraft::CanRemoveSlot(uint32 group, uint32 slot) const noexcept {
    if (!HasSlotAt(group, slot) || CanRenameSlot(group, slot)) {
        return HasSlotAt(group, slot);
    }

    uint32 count = 0;
    for (const AnimationSlotGroup& listed : groups_) {
        for (const Name& name : listed.slots) {
            count += name == defaultSlot_ ? 1 : 0;
        }
    }

    return count > 1;
}

bool AnimationSlotGroupDraft::CanRemoveGroup(uint32 group) const noexcept {
    if (group >= groups_.Size() || !(groups_[group].name == defaultGroup_)) {
        return group < groups_.Size();
    }

    uint32 count = 0;
    for (const AnimationSlotGroup& listed : groups_) {
        count += listed.name == defaultGroup_ ? 1 : 0;
    }

    return count > 1;
}

// ---- 편집 ----

template <class Edit>
Result<void> AnimationSlotGroupDraft::Change(Edit&& edit) noexcept {
    AnimationSlotGroupDraft next(groups_.GetAllocator());
    auto done = next.CopyFrom(*this);
    done = done ? edit(next.groups_) : Move(done);
    done = done ? next.AddDefaults() : Move(done);
    if (done) {
        *this = Move(next);
    }

    return done;
}

Result<uint32> AnimationSlotGroupDraft::AddGroup(Name name) noexcept {
    auto done = CheckNewName(name);
    done = done ? Change([&](Array<AnimationSlotGroup>& groups) noexcept {
        AnimationSlotGroup made(groups.GetAllocator());
        made.name = name;
        return groups.TryPushBack(Move(made));
    })
                : Move(done);
    return done ? Result<uint32>::Success(static_cast<uint32>(groups_.Size() - 1))
                : Result<uint32>::Failure(done.Error());
}

Result<uint32> AnimationSlotGroupDraft::AddSlot(uint32 group, Name name) noexcept {
    if (group >= groups_.Size()) {
        return Result<uint32>::Failure(ErrorCode::InvalidArgument);
    }

    auto done = CheckNewName(name);
    done = done ? Change([&](Array<AnimationSlotGroup>& groups) noexcept {
        return groups[group].slots.TryPushBack(name);
    })
                : Move(done);
    return done ? Result<uint32>::Success(static_cast<uint32>(groups_[group].slots.Size() - 1))
                : Result<uint32>::Failure(done.Error());
}

Result<void> AnimationSlotGroupDraft::RenameSlot(uint32 group, uint32 slot, Name name) noexcept {
    if (!CanRenameSlot(group, slot)) {
        return Result<void>::Failure(HasSlotAt(group, slot) ? ErrorCode::PermissionDenied
                                                            : ErrorCode::InvalidArgument);
    }

    if (auto checked = CheckNewName(name); !checked) {
        return checked;
    }

    groups_[group].slots[slot] = name;
    return Result<void>::Success();
}

Result<void> AnimationSlotGroupDraft::RemoveSlot(uint32 group, uint32 slot) noexcept {
    if (!CanRemoveSlot(group, slot)) {
        return Result<void>::Failure(HasSlotAt(group, slot) ? ErrorCode::PermissionDenied
                                                            : ErrorCode::InvalidArgument);
    }

    return Change([&](Array<AnimationSlotGroup>& groups) noexcept {
        return groups[group].slots.TryRemoveAt(slot);
    });
}

Result<void> AnimationSlotGroupDraft::RemoveGroup(uint32 group) noexcept {
    if (!CanRemoveGroup(group)) {
        return Result<void>::Failure(group < groups_.Size() ? ErrorCode::PermissionDenied
                                                            : ErrorCode::InvalidArgument);
    }

    return Change(
        [&](Array<AnimationSlotGroup>& groups) noexcept { return groups.TryRemoveAt(group); });
}

Result<uint32> AnimationSlotGroupDraft::MoveSlot(uint32 group, uint32 slot,
                                                 uint32 target) noexcept {
    if (!HasSlotAt(group, slot) || target >= groups_.Size() ||
        !animation_slot_group_draft::IsUsableName(groups_[group].slots[slot])) {
        return Result<uint32>::Failure(ErrorCode::InvalidArgument);
    }

    const Name name = groups_[group].slots[slot];
    uint32 count = 0;
    for (const AnimationSlotGroup& listed : groups_) {
        for (const Name& other : listed.slots) {
            count += other == name ? 1 : 0;
        }
    }

    if (group == target && count == 1) {
        return Result<uint32>::Success(slot);
    }

    const auto done = Change([&](Array<AnimationSlotGroup>& groups) noexcept -> Result<void> {
        for (AnimationSlotGroup& listed : groups) {
            for (usize at = listed.slots.Size(); at > 0; --at) {
                if (!(listed.slots[at - 1] == name)) {
                    continue;
                }

                if (auto removed = listed.slots.TryRemoveAt(at - 1); !removed) {
                    return removed;
                }
            }
        }

        return groups[target].slots.TryPushBack(name);
    });
    return done ? Result<uint32>::Success(static_cast<uint32>(groups_[target].slots.Size() - 1))
                : Result<uint32>::Failure(done.Error());
}

// ---- 견주기 ----

Result<void> AnimationSlotGroupDraft::Compare(const AnimationSlotGroupDraft& next,
                                              Array<AnimationSlotChange>& out) const noexcept {
    out.Clear();
    for (uint32 group = 0; group < groups_.Size(); ++group) {
        for (uint32 slot = 0; slot < groups_[group].slots.Size(); ++slot) {
            const Name name = groups_[group].slots[slot];
            const Optional<Place> first = FindSlot(name);
            // 겹친 이름은 첫 자리에서만 본다. 빈 이름의 항목은 아무도 쓰지 않는다.
            if (name.IsNone() || first->group != group || first->slot != slot) {
                continue;
            }

            const Optional<Place> found = next.FindSlot(name);
            const Name from = groups_[group].name;
            const Name to = found ? next.groups_[found->group].name : Name{};
            if (found && from == to) {
                continue;
            }

            if (auto added =
                    out.TryPushBack(AnimationSlotChange{name, from, to, !found.HasValue()});
                !added) {
                return added;
            }
        }
    }

    return Result<void>::Success();
}

} // namespace rocks
