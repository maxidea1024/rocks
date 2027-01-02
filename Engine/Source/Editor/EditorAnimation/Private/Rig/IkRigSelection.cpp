#include "IkRigSelection.h"

#include "IkRigSnapshot.h"

#include <Core/Move.h>

namespace rocks::editor {

namespace ik_rig_selection {

bool Contains(Span<const Name> names, Name name) noexcept {
    for (const Name other : names) {
        if (other == name) {
            return true;
        }
    }

    return false;
}

// before의 같은 자리에서 이름만 바뀐 줄이면 새 이름을, 그대로 있으면 name을, 없어졌으면 빈 이름을
// 준다.
Name FollowName(Name name, Span<const Name> before, Span<const Name> after) noexcept {
    if (Contains(after, name)) {
        return name;
    }

    // 줄이 늘거나 줄었으면 자리가 같은 줄이라고 볼 수 없다.
    if (before.Size() != after.Size()) {
        return {};
    }

    for (usize index = 0; index < before.Size(); ++index) {
        if (before[index] == name) {
            return Contains(before, after[index]) ? Name{} : after[index];
        }
    }

    return {};
}

bool HasSettings(const IkRigItem& item, const IkRigSnapshot& snapshot) noexcept {
    const IkRigSolverSnapshot* const solver = snapshot.FindSolver(item.solver);
    if (solver == nullptr) {
        return false;
    }

    return item.kind == IkRigItemKind::GoalSettings ? solver->goalSettings.Contains(item.name)
                                                    : solver->boneSettings.Contains(item.name);
}

} // namespace ik_rig_selection

IkRigSelection::IkRigSelection(Allocator& allocator) noexcept
    : items_(allocator), solvers_(allocator), chains_(allocator), goalNames_(allocator),
      chainNames_(allocator) {
}

Array<Name> IkRigSelection::Names(IkRigItemKind kind) const noexcept {
    Array<Name> names(items_.GetAllocator());
    for (const IkRigItem& item : items_) {
        if (item.kind == kind && !names.TryPushBack(item.name)) {
            names.Clear();
            break;
        }
    }

    return names;
}

Array<IkRigSettingKey> IkRigSelection::Settings(IkRigItemKind kind) const noexcept {
    Array<IkRigSettingKey> keys(items_.GetAllocator());
    for (const IkRigItem& item : items_) {
        if (item.kind == kind && !keys.TryPushBack({item.solver, item.name})) {
            keys.Clear();
            break;
        }
    }

    return keys;
}

Array<IkRigItem> IkRigSelection::ShownItems() const noexcept {
    Array<IkRigItem> shown(items_.GetAllocator());
    for (const IkRigItem& item : items_) {
        if (item.kind == items_[0].kind && !shown.TryPushBack(item)) {
            shown.Clear();
            break;
        }
    }

    return shown;
}

template <class Item>
Result<void> IkRigSelection::Replace(Array<Item>& target, Span<const Item> items,
                                     IkRigFocus focus) noexcept {
    Array<Item> picked(target.GetAllocator());
    for (const Item& item : items) {
        if (picked.Contains(item)) {
            continue;
        }

        if (auto added = picked.TryPushBack(item); !added) {
            return added;
        }
    }

    const bool isSame = picked == target;
    target = Move(picked);
    revision_ += isSame ? 0 : 1;
    SetFocus(target.IsEmpty() ? IkRigFocus::Asset : focus);
    return Result<void>::Success();
}

Result<void> IkRigSelection::SetItems(Span<const IkRigItem> items) noexcept {
    return Replace(items_, items, IkRigFocus::Items);
}

Result<void> IkRigSelection::ToggleItem(const IkRigItem& item) noexcept {
    if (const usize found = items_.Find(item); found != items_.NotFound) {
        (void)items_.TryRemoveAt(found);
    } else if (auto added = items_.TryPushBack(item); !added) {
        return added;
    }

    ++revision_;
    SetFocus(items_.IsEmpty() ? IkRigFocus::Asset : IkRigFocus::Items);
    return Result<void>::Success();
}

Result<void> IkRigSelection::SetSolvers(Span<const ObjectHandle> solvers) noexcept {
    return Replace(solvers_, solvers, IkRigFocus::Solvers);
}

Result<void> IkRigSelection::SetChains(Span<const Name> chains) noexcept {
    return Replace(chains_, chains, IkRigFocus::Chains);
}

void IkRigSelection::ShowAsset() noexcept {
    SetFocus(IkRigFocus::Asset);
}

void IkRigSelection::Clear() noexcept {
    if (!items_.IsEmpty() || !solvers_.IsEmpty() || !chains_.IsEmpty()) {
        items_.Clear();
        solvers_.Clear();
        chains_.Clear();
        ++revision_;
    }

    SetFocus(IkRigFocus::Asset);
}

void IkRigSelection::Follow(const IkRigSnapshot& snapshot) noexcept {
    using namespace ik_rig_selection;
    bool isChanged = false;
    for (usize index = items_.Size(); index > 0; --index) {
        IkRigItem& item = items_[index - 1];
        if (item.kind == IkRigItemKind::Bone) {
            continue;
        }

        if (item.kind != IkRigItemKind::BoneSettings) {
            const Name name = FollowName(item.name, goalNames_.View(), snapshot.goals.View());
            isChanged = isChanged || name != item.name;
            item.name = name;
        }

        const bool isGone = item.name.IsNone() ||
                            (item.kind != IkRigItemKind::Goal && !HasSettings(item, snapshot));
        if (isGone) {
            (void)items_.TryRemoveAt(index - 1);
            isChanged = true;
        }
    }

    for (usize index = chains_.Size(); index > 0; --index) {
        const Name name =
            FollowName(chains_[index - 1], chainNames_.View(), snapshot.chains.View());
        isChanged = isChanged || name != chains_[index - 1];
        chains_[index - 1] = name;
        if (name.IsNone()) {
            (void)chains_.TryRemoveAt(index - 1);
        }
    }

    for (usize index = solvers_.Size(); index > 0; --index) {
        if (snapshot.FindSolver(solvers_[index - 1]) == nullptr) {
            (void)solvers_.TryRemoveAt(index - 1);
            isChanged = true;
        }
    }

    // 적지 못하면 다음 이름 바꾸기 뒤에 고른 것이 풀릴 뿐이다.
    goalNames_.Clear();
    chainNames_.Clear();
    if (!goalNames_.TryAppend(snapshot.goals.View()) ||
        !chainNames_.TryAppend(snapshot.chains.View())) {
        goalNames_.Clear();
        chainNames_.Clear();
    }

    if (!isChanged) {
        return;
    }

    ++revision_;
    if ((focus_ == IkRigFocus::Items && items_.IsEmpty()) ||
        (focus_ == IkRigFocus::Solvers && solvers_.IsEmpty()) ||
        (focus_ == IkRigFocus::Chains && chains_.IsEmpty())) {
        focus_ = IkRigFocus::Asset;
    }
}

void IkRigSelection::SetFocus(IkRigFocus focus) noexcept {
    if (focus_ != focus) {
        focus_ = focus;
        ++revision_;
    }
}

} // namespace rocks::editor
