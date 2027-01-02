#include "PlacedPrefabLookup.h"

#include "StructuralEntry.h"

#include <Base/Compiler.h>
#include <Core/Containers/HashMap.h>
#include <Core/Containers/HashSet.h>
#include <EditorBackend/WorldEditing/PlacedPrefab.h>
#include <Object/InstancedStruct.h>
#include <Prefab/PrefabInstance.h>
#include <Prefab/PrefabLevelPlacements.h>
#include <Prefab/PrefabPlacement.generated.h>
#include <Prefab/PrefabSpawn.h>
#include <Prefab/PrefabSubsystem.h>
#include <World/World.h>

namespace rocks::editor::detail {

PlacedPrefabServices FindPlacedPrefabServices(const World& world) noexcept {
    const PrefabSubsystem* subsystem = world.GetSubsystem<PrefabSubsystem>();
    return subsystem != nullptr
               ? PlacedPrefabServices{subsystem->Prefabs(), subsystem->Placements()}
               : PlacedPrefabServices{};
}

Result<void> AppendInstanceActors(const World& world, PrefabInstanceId id,
                                  const PrefabInstanceRecord& record,
                                  Array<ObjectHandle>& out) noexcept {
    if (auto reserved = out.TryReserve(out.Size() + record.actors.Size()); !reserved) {
        return reserved;
    }

    for (const ObjectHandle actor : record.actors) {
        if (world.GetActorLedgerInstance(actor) == id.slot) {
            (void)out.TryPushBack(actor); // 예약했다
        }
    }

    return Result<void>::Success();
}

Result<void> AppendInstanceNodes(World& world, const PrefabWorld& prefabs,
                                 const PlacedPrefabTarget& target,
                                 Array<ObjectHandle>& nodes) noexcept {
    const PrefabInstanceId id = prefabs.FindInstanceByGuid(target.key);
    const PrefabInstanceRecord* record = prefabs.FindInstance(id);
    if (record == nullptr) {
        return Result<void>::Success();
    }

    Array<ObjectHandle> actors(nodes.GetAllocator());
    if (auto listed = AppendInstanceActors(world, id, *record, actors); !listed) {
        return listed;
    }

    for (const ObjectHandle actor : actors) {
        if (auto collected = world.CollectSubtree(actor, nodes); !collected) {
            return collected;
        }
    }

    return Result<void>::Success();
}

Result<void> SplitPlacedActors(World& world, Span<const ObjectHandle> actors, StringView action,
                               Array<ObjectHandle>& plain,
                               Array<PlacedPrefabTarget>& instances) noexcept {
    const PlacedPrefabServices services = FindPlacedPrefabServices(world);
    HashSet<Guid> seen(plain.GetAllocator());
    for (const ObjectHandle actor : actors) {
        if (!IsPlacedPrefabObject(world, actor)) {
            if (auto pushed = plain.TryPushBack(actor); !pushed) {
                return pushed;
            }

            continue;
        }

        const PrefabInstanceRecord* record =
            services.IsValid() ? services.prefabs->FindInstance(services.prefabs->InstanceOf(actor))
                               : nullptr;
        if (record == nullptr) {
            return RefusePlacedPrefab(world, Span<const ObjectHandle>(&actor, 1), action);
        }

        if (seen.Contains(record->key)) {
            continue;
        }

        if (auto added = seen.Add(record->key); !added) {
            return Result<void>::Failure(added.Error());
        }

        if (auto pushed = instances.TryPushBack(
                PlacedPrefabTarget{record->key, record->level, record->instanceGuid});
            !pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
}

Result<void> AppendKeptPlacements(const World& world, const PrefabLevelPlacements& placements,
                                  ObjectHandle level, Array<KeptPlacedPrefab>& out) noexcept {
    if (placements.FailedCount(level) == 0) {
        return Result<void>::Success();
    }

    auto owner = world.GetLevelInstanceGuid(level);
    if (!owner) {
        return Result<void>::Failure(owner.Error());
    }

    Array<InstancedStruct<>> elements(placements.GetAllocator());
    if (auto listed = placements.CollectFailed(level, elements); !listed) {
        return listed;
    }

    if (auto reserved = out.TryReserve(out.Size() + elements.Size()); !reserved) {
        return reserved;
    }

    for (const InstancedStruct<>& element : elements) {
        const PrefabPlacement* placement = element.Get<PrefabPlacement>();
        if (placement == nullptr) {
            continue;
        }

        const Guid& outer =
            placement->levelInstanceGuid != Guid{} ? placement->levelInstanceGuid : owner.Value();
        KeptPlacedPrefab kept;
        kept.target = PlacedPrefabTarget{PrefabInstanceKey(outer, placement->instanceGuid), level,
                                         placement->instanceGuid};
        kept.prefab = placement->prefab.asset;
        kept.transform = placement->transform;
#if ROCKS_WITH_EDITOR_DATA
        kept.folder = placement->folderId;
#endif
        (void)out.TryPushBack(kept); // 예약했다
    }

    return Result<void>::Success();
}

namespace {

// 모든 Level의 보관한 배치를 열쇠마다 하나씩 kept에 더한다(같은 열쇠가 둘이면 앞의 것이다).
Result<void> CollectKeptTargets(World& world, const PrefabLevelPlacements& placements,
                                HashMap<Guid, PlacedPrefabTarget>& kept) noexcept {
    Array<KeptPlacedPrefab> listed(placements.GetAllocator());
    Result<void> collected = Result<void>::Success();
    world.ForEachLevel([&](ObjectHandle level) noexcept {
        if (collected) {
            collected = AppendKeptPlacements(world, placements, level, listed);
        }
    });
    if (!collected) {
        return collected;
    }

    for (const KeptPlacedPrefab& entry : listed) {
        if (auto added = kept.FindOrAdd(entry.target.key, entry.target); !added) {
            return Result<void>::Failure(added.Error());
        }
    }

    return Result<void>::Success();
}

} // namespace

Result<void> FindPlacedTargets(World& world, const PlacedPrefabServices& services,
                               Span<const Guid> keys, Array<PlacedPrefabTarget>& targets) noexcept {
    Allocator& allocator = targets.GetAllocator();
    HashSet<Guid> seen(allocator);
    HashMap<Guid, PlacedPrefabTarget> kept(allocator);
    bool listedKept = false;
    for (const Guid& key : keys) {
        if (key == Guid{} || seen.Contains(key)) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        if (auto added = seen.Add(key); !added) {
            return Result<void>::Failure(added.Error());
        }

        PlacedPrefabTarget target;
        const PrefabInstanceRecord* record =
            services.prefabs->FindInstance(services.prefabs->FindInstanceByGuid(key));
        if (record != nullptr) {
            target = PlacedPrefabTarget{record->key, record->level, record->instanceGuid};
        } else {
            if (!listedKept) {
                if (auto listed = CollectKeptTargets(world, *services.placements, kept); !listed) {
                    return listed;
                }

                listedKept = true;
            }

            const PlacedPrefabTarget* found = kept.Find(key);
            if (found == nullptr) {
                return Result<void>::Failure(ErrorCode::NotFound);
            }

            target = *found;
        }

        if (auto pushed = targets.TryPushBack(target); !pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
}

} // namespace rocks::editor::detail
