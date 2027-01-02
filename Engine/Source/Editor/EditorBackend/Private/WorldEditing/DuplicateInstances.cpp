#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "DuplicateInstances.h"

#include <Core/Algorithms.h>
#include <Core/Guid.h>
#include <Object/ObjectRegistry.h>
#include <Prefab/PrefabLevelPlacements.h>
#include <Prefab/PrefabPlacement.generated.h>
#include <Prefab/PrefabPlacement.h>
#include <PrefabEditor/PrefabPlacementSync.h>
#include <World/World.h>

namespace rocks::editor::detail {

DuplicateInstances::DuplicateInstances(Allocator& allocator, World& world) noexcept
    : allocator_(allocator), world_(world), copies_(allocator), targets_(allocator),
      objects_(allocator), pairs_(allocator), made_(allocator) {
}

Result<void> DuplicateInstances::Capture(PrefabPlacementSync& sync,
                                         const PlacedPrefabServices& services,
                                         Span<const PlacedPrefabTarget> sources) noexcept {
    Array<ObjectHandle> nodes(allocator_);
    for (const PlacedPrefabTarget& source : sources) {
        const PrefabInstanceId id = services.prefabs->FindInstanceByGuid(source.key);
        if (services.prefabs->FindInstance(id) == nullptr) {
            return Result<void>::Failure(ErrorCode::StaleHandle);
        }

        auto fresh = TryNewGuid();
        if (!fresh) {
            return Result<void>::Failure(fresh.Error());
        }

        auto made = UniquePtr<PrefabPlacementCopy>::TryMake(allocator_, allocator_);
        if (!made) {
            return Result<void>::Failure(made.Error());
        }

        PrefabPlacementCopy& copy = *made.Value();
        if (auto captured = CapturePrefabPlacementCopy(sync, id, fresh.Value(), copy); !captured) {
            return captured;
        }

        auto owner = world_.GetLevelInstanceGuid(copy.level);
        if (!owner) {
            return Result<void>::Failure(owner.Error());
        }

        nodes.Clear();
        if (auto listed = AppendInstanceNodes(world_, *services.prefabs, source, nodes); !listed) {
            return listed;
        }

        const auto index = static_cast<uint32>(copies_.Size());
        for (const ObjectHandle node : nodes) {
            if (auto added = objects_.FindOrAdd(node, index); !added) {
                return Result<void>::Failure(added.Error());
            }
        }

        if (auto pushed = copies_.TryPushBack(Move(made.Value())); !pushed) {
            return pushed;
        }

        const PlacedPrefabTarget target{PrefabInstanceKey(owner.Value(), fresh.Value()),
                                        copies_[index]->level, fresh.Value()};
        if (auto pushed = targets_.TryPushBack(target); !pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
}

Result<void> DuplicateInstances::AddEntityIds(DuplicateEntityIds& ids) const noexcept {
    for (const auto& copy : copies_) {
        auto owner = world_.GetLevelInstanceGuid(copy->level);
        if (!owner) {
            return Result<void>::Failure(owner.Error());
        }

        for (const PrefabCopyEntity& entity : copy->entities) {
            if (auto added = ids.Add(copy->level, owner.Value(), entity.ids.from, entity.ids.to,
                                     world_.GetEntityId(entity.actor));
                !added) {
                return added;
            }
        }
    }

    return Result<void>::Success();
}

Result<void> DuplicateInstances::RemapEntities(const DuplicateEntityIds& ids) noexcept {
    Array<EntityRemap> table(allocator_);
    ObjectHandle level{};
    for (const auto& copy : copies_) {
        // 이어진 인스턴스는 대개 같은 Level이라 표를 다시 만들지 않는다.
        if (level.IsNull() || !(level == copy->level)) {
            if (auto made = ids.MakeTable(copy->level, table); !made) {
                return made;
            }

            level = copy->level;
        }

        if (auto remapped = RemapPrefabCopyEntities(allocator_, *copy, table.View()); !remapped) {
            return remapped;
        }
    }

    return Result<void>::Success();
}

Result<void> DuplicateInstances::Spawn(const PlacedPrefabServices& services,
                                       const Vec3d& offset) noexcept {
    for (const auto& copy : copies_) {
        Transform at = copy->transform;
        at.translation = at.translation + offset;
        auto made = SpawnPrefabPlacementCopy(*services.placements, *copy, at);
        if (!made) {
            return Result<void>::Failure(made.Error());
        }

        if (auto paired = AppendPrefabCopyPairs(*services.prefabs, made.Value(), *copy, pairs_);
            !paired) {
            return paired;
        }
    }

    // 표의 순회 차례에 기대지 않게 한다.
    algo::Sort(pairs_.View(),
               [](const ObjectReplacement& left, const ObjectReplacement& right) noexcept {
                   return ObjectHandleLess(left.from, right.from);
               });
    if (!made_.Reserve(pairs_.Size())) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    for (const ObjectReplacement& pair : pairs_) {
        if (auto added = made_.FindOrAdd(pair.from, pair.to); !added) {
            return Result<void>::Failure(added.Error());
        }
    }

    return Result<void>::Success();
}

bool DuplicateInstances::HasCopy(ObjectHandle object) const noexcept {
    const uint32* index = objects_.Find(object);
    return index != nullptr && copies_[*index]->numbers.Contains(object);
}

ObjectHandle DuplicateInstances::FindCopy(ObjectHandle object) const noexcept {
    const ObjectHandle* made = made_.Find(object);
    return made != nullptr ? *made : ObjectHandle{};
}

} // namespace rocks::editor::detail

#endif // ROCKS_WITH_EDITOR_DATA
