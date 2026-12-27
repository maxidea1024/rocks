#include "NetWorldReplication.h"

#include "NetGameLog.h"
#include "NetTold.h"

#include <NetReplication/NetTypeNames.h>
#include <Object/ObjectRegistry.h>
#include <World/Actor.generated.h>
#include <World/Component.generated.h>
#include <World/PrefabOrigins.h>
#include <World/SceneComponent.generated.h>
#include <World/SoftEntityId.generated.h>
#include <World/World.h>

// 실행 중에 prefab으로 만든 Actor를 등록하는 부분이다(Docs/Design/GameNetworking 6.59절).
namespace rocks::net {

StringView NetWorldReplication::WhyPrefabRefused(ObjectHandle actor) const noexcept {
    const PrefabActorOrigin* origin = world_.FindPrefabOrigin(actor);
    if (origin == nullptr) {
        return world_.GetActorLedgerEntry(actor) != 0
                   ? "it was spawned from a prefab before the server opened"
                   : "";
    }

    const PrefabInstanceOrigin& instance = *origin->instance;
    if (instance.prefab.IsNull()) {
        return "its prefab was not loaded from an asset";
    }

    if (instance.layered) {
        return "its instance adds another prefab, which the prefab asset does not have";
    }

    if (instance.customFrame) {
        return "its instance was spawned with an entity frame";
    }

    if (origin->root == NoPrefabRoot) {
        return "an override added it, and the prefab asset does not have it";
    }

    if (instance.rootCount > NetObjectOrigin::MaxRoots) {
        return "its prefab has more than 1024 actors";
    }

    return origin->componentCount > NetObjectOrigin::MaxPlacedIndex
               ? "it has more than 1023 components"
               : "";
}

void NetWorldReplication::RefusePrefab(ObjectHandle actor, StringView why) noexcept {
    (void)world_.MarkActorReplicationRefused(actor);
    NoteCannotLead(actor);
    const PrefabActorOrigin* origin = world_.FindPrefabOrigin(actor);
    // 에셋이 없는 원형은 장부의 칸으로 가른다.
    const Guid prefab = origin != nullptr ? origin->instance->prefab.value : Guid{};
    const PrefabTold told{.prefab = prefab,
                          .entry = prefab != Guid{} ? 0 : world_.GetActorLedgerEntry(actor),
                          .why = why};
    if (RememberFirst(toldPrefabs_, told)) {
        auto type = world_.Objects().AcquireType(world_.Access(), actor);
        Log::Error(LogNetGame, "Actors of {Type} from prefab {Prefab} are not replicated: {Why}",
                   type ? NetTypeName(type.Value()) : StringView("an unknown type"), told.prefab,
                   why);
    }
}

Result<NetObjectOrigin> NetWorldReplication::OriginOf(ObjectHandle actor) noexcept {
    using Read = Result<NetObjectOrigin>;
    const PrefabActorOrigin* origin = world_.FindPrefabOrigin(actor);
    if (origin == nullptr) {
        return Read::Success(NetObjectOrigin{});
    }

    removedParts_.Clear();
    for (const uint16 removed : origin->removed) {
        if (auto added = removedParts_.TryPushBack(removed); !added) {
            return Read::Failure(added.Error());
        }
    }

    const PrefabInstanceOrigin& instance = *origin->instance;
    NetObjectOrigin result{.prefab = instance.prefab.value,
                           .layout = instance.layout,
                           .root = origin->root,
                           .removed = removedParts_.View()};
    if (instance.rootCount > 1) {
        result.instance = instance.instance;
        result.levelInstance = instance.levelInstance;
        result.removedRoots = instance.removedRoots.View();
    }

    return Read::Success(result);
}

void NetWorldReplication::CheckPrefabActor(ObjectHandle actor) noexcept {
    CheckEntityFields(actor);
    const PrefabActorOrigin* origin = world_.FindPrefabOrigin(actor);
    if (origin == nullptr) {
        return;
    }

    const PrefabInstanceOrigin& instance = *origin->instance;
    const Guid prefab = instance.prefab.value;
    if (instance.overridden && RememberFirst(toldOverridden_, prefab)) {
        Log::Warning(LogNetGame,
                     "Prefab {Prefab} was spawned with overrides. Clients create its actors from "
                     "the prefab alone, so they only see what is replicated. Save the overrides "
                     "as a prefab variant if clients need the rest",
                     prefab);
    }

    if (instance.rootCount < 2) {
        return;
    }

    // 함께 저장된 다른 Actor에 붙은 것 가운데 클라이언트에서는 붙지 않는 것이다.
    components_.Clear();
    struct Attached {
        ObjectHandle root{};
        bool follows = false;
        bool copied = false;
    };
    const auto state = world_.With<Actor>(actor, [&](Actor& value) noexcept {
        return Attached{.root = value.RootComponent(),
                        .follows = value.Replication().replicateTransform,
                        .copied = static_cast<bool>(components_.TryAppend(value.Components()))};
    });
    if (!state || !state.Value().copied) {
        return; // 알림을 하나 놓칠 뿐이다
    }

    for (const ObjectHandle component : components_) {
        const auto parent = world_.With<SceneComponent>(
            component, [](SceneComponent& scene) noexcept { return scene.Parent(); });
        const ObjectHandle other = parent ? world_.GetOwningActor(parent.Value()) : ObjectHandle{};
        const PrefabActorOrigin* beside = world_.FindPrefabOrigin(other);
        if (other == actor || beside == nullptr || beside->instance != origin->instance) {
            continue;
        }

        const bool isRoot = component == state.Value().root;
        const auto replicated = world_.With<Component>(
            component, [](Component& value) noexcept { return value.IsReplicated(); });
        const bool attaches = isRoot ? state.Value().follows : replicated && replicated.Value();
        if (!attaches && RememberFirst(toldLoose_, prefab)) {
            Log::Warning(LogNetGame,
                         "Prefab {Prefab} attaches {Part} of actor {Root} to another of its "
                         "actors, but clients will not attach it: {Fix}",
                         prefab, StringView(isRoot ? "the root" : "a component"), origin->root,
                         StringView(isRoot ? "turn on ReplicateTransform for the actor"
                                           : "turn on Replicated for the component"));
        }
    }
}

void NetWorldReplication::CheckEntityFields(ObjectHandle actor) noexcept {
    const auto level = world_.GetActorLevel(actor);
    const auto instance = level ? world_.GetLevelInstanceGuid(level.Value())
                                : Result<Guid>::Failure(ErrorCode::NotFound);
    if (!instance || instance.Value() == Guid{}) {
        return;
    }

    const auto check = [this](TypeId type) noexcept {
        const uint32 found = types_.Table().Find(type);
        if (found == NetSchemaTable::NotFound) {
            return;
        }

        const NetTypeSchema& schema = *types_.Table().At(found);
        for (const NetValueNode& node : schema.Schema().Nodes()) {
            if (node.type == GeneratedType<SoftEntityId>::Id() &&
                RememberFirst(toldEntityFields_, type)) {
                Log::Warning(LogNetGame,
                             "{Type} replicates a SoftEntityId, but was spawned into a level "
                             "instance. Clients cannot find the entity it names from there; "
                             "replicate an object reference instead",
                             schema.Schema().Name());
            }
        }
    };
    if (auto type = world_.Objects().AcquireType(world_.Access(), actor); type) {
        check(type.Value().Id());
    }

    for (const NetBasePart& part : baseParts_) {
        check(part.type);
    }
}

} // namespace rocks::net
