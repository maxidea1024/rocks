#include "SavedChildren.h"

namespace rocks::world_save {

Result<void> SavedChildren::Set(const Guid& entity, SavedChild&& child) noexcept {
    SavedChild* known = records_.Find(entity);
    if (known != nullptr && known->parent == child.parent) {
        *known = Move(child);
        return Result<void>::Success();
    }

    const Guid parent = child.parent;
    const Guid before = known != nullptr ? known->parent : Guid{};
    auto list = byParent_.FindOrAddWith(parent, [this]() noexcept {
        return Result<Array<Guid>>::Success(Array<Guid>(*allocator_));
    });
    if (!list) {
        return Result<void>::Failure(list.Error());
    }

    if (auto pushed = list.Value().value->TryPushBack(entity); !pushed) {
        if (list.Value().value->IsEmpty()) {
            byParent_.Erase(parent);
        }

        return pushed;
    }

    if (auto stored = records_.InsertOrAssign(entity, Move(child)); !stored) {
        Unlink(entity, parent);
        return Result<void>::Failure(stored.Error());
    }

    if (before != Guid{}) {
        Unlink(entity, before);
    }

    return Result<void>::Success();
}

void SavedChildren::Unlink(const Guid& entity, const Guid& parent) noexcept {
    Array<Guid>* list = byParent_.Find(parent);
    const usize at = list != nullptr ? list->Find(entity) : Array<Guid>::NotFound;
    if (at == Array<Guid>::NotFound) {
        return;
    }

    (void)list->TryRemoveAtSwap(at);
    if (list->IsEmpty()) {
        byParent_.Erase(parent);
    }
}

void SavedChildren::Erase(const Guid& entity) noexcept {
    EraseUnder(entity);
    if (const SavedChild* child = records_.Find(entity); child != nullptr) {
        const Guid parent = child->parent;
        records_.Erase(entity);
        Unlink(entity, parent);
    }
}

void SavedChildren::EraseUnder(const Guid& parent) noexcept {
    // 가장 깊은 것부터 하나씩 지운다. 재귀와 할당이 없다.
    while (const Array<Guid>* list = byParent_.Find(parent)) {
        Guid above = parent;
        Guid entity = (*list)[list->Size() - 1];
        while (const Array<Guid>* below = byParent_.Find(entity)) {
            above = entity;
            entity = (*below)[below->Size() - 1];
        }

        records_.Erase(entity);
        Unlink(entity, above);
    }
}

bool SavedChildren::ReachesRoot(const SavedChild& child) const noexcept {
    const SavedChild* current = &child;
    for (uint32 depth = 0; depth < MaxDepth; ++depth) {
        if (current->parent == child.root) {
            return true;
        }

        current = records_.Find(current->parent);
        if (current == nullptr || current->root != child.root ||
            current->rootFromLevel != child.rootFromLevel) {
            return false;
        }
    }

    return false;
}

} // namespace rocks::world_save
