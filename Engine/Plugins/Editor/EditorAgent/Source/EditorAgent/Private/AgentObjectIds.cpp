#include "AgentObjectIds.h"

#include <World/World.h>

namespace rocks::editor {

uint32 AgentObjectIds::IdOf(ObjectHandle handle, const Guid& entity) noexcept {
    if (handle.IsNull()) {
        return 0;
    }

    if (const uint32* known = byHandle_.Find(handle)) {
        return *known;
    }

    const bool named = entity != Guid{};
    if (named) {
        if (const uint32* known = byEntity_.Find(entity)) {
            const uint32 id = *known;
            Entry* const entry = byId_.Find(id);
            if (entry == nullptr || !byHandle_.Insert(handle, id)) {
                return 0;
            }

            entry->handle = handle;
            return id;
        }
    }

    // 표에 넣지 못한 번호는 버린다. 다음에 새 번호를 받을 뿐이다.
    const uint32 id = next_++;
    if (!byId_.Insert(id, Entry{handle, entity}) || !byHandle_.Insert(handle, id)) {
        return 0;
    }

    if (named && (!byEntity_.Insert(entity, id) || !named_.TryPushBack(Named{id, entity}))) {
        return 0;
    }

    return id;
}

ObjectHandle AgentObjectIds::HandleOf(uint32 id) const noexcept {
    const Entry* const entry = byId_.Find(id);
    return entry != nullptr ? entry->handle : ObjectHandle{};
}

ObjectHandle AgentObjectIds::ObjectOf(uint32 id, World& world) const noexcept {
    const Entry* const entry = byId_.Find(id);
    if (entry == nullptr) {
        return {};
    }

    const auto isAlive = [&world](ObjectHandle object) noexcept {
        return !object.IsNull() &&
               static_cast<bool>(world.Objects().AcquireType(world.Access(), object));
    };
    if (isAlive(entry->handle)) {
        return entry->handle;
    }

    // 다시 연 레벨이거나 undo가 다른 handle로 되살렸다.
    const ObjectHandle actor = world.FindActorByEntityId(entry->entity);
    return isAlive(actor) ? actor : ObjectHandle{};
}

void AgentObjectIds::ForgetObjects() noexcept {
    byHandle_.Clear();
    static_cast<void>(byId_.EraseIf(
        [](const uint32&, const Entry& entry) noexcept { return entry.entity == Guid{}; }));
    byId_.ForEach([](const uint32&, Entry& entry) noexcept { entry.handle = {}; });
}

void AgentObjectIds::Reset(uint32 next) noexcept {
    byId_.Clear();
    byHandle_.Clear();
    byEntity_.Clear();
    named_.Clear();
    next_ = next;
}

void AgentObjectIds::Restore(const Named& name, bool isMine) noexcept {
    if (!byId_.Insert(name.id, Entry{{}, name.entity})) {
        return;
    }

    if (isMine) {
        static_cast<void>(byEntity_.InsertOrAssign(name.entity, name.id));
        static_cast<void>(named_.TryPushBack(name));
    } else {
        static_cast<void>(byEntity_.Insert(name.entity, name.id));
    }
}

} // namespace rocks::editor
