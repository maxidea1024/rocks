#include "PrefabMarkStore.h"

#include <Prefab/PrefabInstance.h>
#include <Prefab/PrefabSpawn.h>
#include <PrefabEditor/PrefabExplicitSeed.h>

namespace rocks::editor::detail {

PrefabMarkStore::PrefabMarkStore(Allocator& allocator, PrefabWorld& prefabs) noexcept
    : allocator_(allocator), prefabs_(prefabs), entries_(allocator) {
}

Result<PrefabExplicitOverrides*>
PrefabMarkStore::Acquire(const PrefabInstanceRecord& record) noexcept {
    using Out = PrefabExplicitOverrides*;
    if (PrefabExplicitOverrides* known = Find(record.key, record.level); known != nullptr) {
        return Result<Out>::Success(known);
    }

    auto seeded = UniquePtr<PrefabExplicitOverrides>::TryMake(allocator_, allocator_);
    if (!seeded) {
        return Result<Out>::Failure(seeded.Error());
    }

    if (auto filled = SeedPrefabExplicitOverrides(prefabs_, record, *seeded.Value()); !filled) {
        return Result<Out>::Failure(filled.Error());
    }

    auto added = entries_.FindOrAdd(Guid(record.key), Entry{});
    if (!added) {
        return Result<Out>::Failure(added.Error());
    }

    Entry& entry = *added.Value().value;
    entry.level = record.level;
    entry.marks = Move(seeded.Value());
    return Result<Out>::Success(entry.marks.Get());
}

PrefabExplicitOverrides* PrefabMarkStore::Find(const Guid& key, ObjectHandle level) noexcept {
    Entry* entry = entries_.Find(key);
    return entry != nullptr && entry->level == level ? entry->marks.Get() : nullptr;
}

} // namespace rocks::editor::detail
