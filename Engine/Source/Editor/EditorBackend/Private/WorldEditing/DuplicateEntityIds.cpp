#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "DuplicateEntityIds.h"

#include <ContentHashing/DeriveGuid.h>
#include <Core/Algorithms.h>
#include <Core/Guid.h>
#include <World/World.h>

namespace rocks::editor::detail {

namespace {

bool RemapFromLess(const EntityRemap& left, const EntityRemap& right) noexcept {
    return GuidLess(left.from, right.from);
}

} // namespace

const EntityRemap* FindEntityRemap(Span<const EntityRemap> sorted, const Guid& id) noexcept {
    const usize at = algo::LowerBound(sorted, EntityRemap{id, {}}, &RemapFromLess);
    return at < sorted.Size() && sorted[at].from == id ? &sorted[at] : nullptr;
}

Result<void> DuplicateEntityIds::Add(ObjectHandle level, const Guid& levelInstance,
                                     const Guid& from, const Guid& to,
                                     const Guid& worldId) noexcept {
    if (from == Guid{}) {
        return Result<void>::Success();
    }

    Entry entry;
    entry.level = level;
    entry.local = EntityRemap{from, to};
    entry.world.from = worldId;
    entry.world.to = levelInstance == Guid{}
                         ? to
                         : DeriveGuid(World::LevelInstanceEntityDomain, levelInstance, to);
    return entries_.TryPushBack(entry);
}

Result<void> DuplicateEntityIds::MakeTable(ObjectHandle level,
                                           Array<EntityRemap>& out) const noexcept {
    out.Clear();
    if (auto reserved = out.TryReserve(entries_.Size() * 2); !reserved) {
        return reserved;
    }

    for (const Entry& entry : entries_) {
        if (entry.level == level) {
            (void)out.TryPushBack(entry.local); // 예약했다
        }
    }

    algo::Sort(out.View(), &RemapFromLess);
    const usize locals = out.Size();
    for (const Entry& entry : entries_) {
        // 레벨 인스턴스가 아닌 Level에서는 두 값이 같다.
        if (entry.world.from != Guid{} &&
            FindEntityRemap(out.View().Slice(0, locals), entry.world.from) == nullptr) {
            (void)out.TryPushBack(entry.world);
        }
    }

    algo::Sort(out.View(), &RemapFromLess);
    return Result<void>::Success();
}

} // namespace rocks::editor::detail

#endif // ROCKS_WITH_EDITOR_DATA
