#include "IkRigSelection.h"

#include "IkRigItemFollow.h"
#include "IkRigSnapshot.h"

#include <Core/Move.h>

namespace rocks::editor {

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
    bool isChanged = false;
    for (usize index = items_.Size(); index > 0; --index) {
        IkRigItem& item = items_[index - 1];
        const Name before = item.name;
        const bool isKept = FollowIkRigItem(item, goalNames_.View(), snapshot);
        isChanged = isChanged || !isKept || item.name != before;
        if (!isKept) {
            (void)items_.TryRemoveAt(index - 1);
        }
    }

    for (usize index = chains_.Size(); index > 0; --index) {
        const Name name =
            FollowIkRigName(chains_[index - 1], chainNames_.View(), snapshot.chains.View());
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
