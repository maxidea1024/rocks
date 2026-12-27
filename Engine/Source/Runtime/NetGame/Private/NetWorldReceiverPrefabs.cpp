#include "NetWorldReceiver.h"

#include "NetGameLog.h"
#include "NetPlacedParts.h"
#include "NetTold.h"

#include <ContentHashing/DeriveGuid.h>
#include <Core/Move.h>
#include <NetGame/NetTransform.generated.h>
#include <Prefab/PrefabArchetype.h>
#include <Prefab/PrefabSpawn.h>
#include <World/World.h>

// 서버가 prefab으로 만든 Actor를 이쪽의 같은 prefab에서 만드는 부분이다(Docs/Design/GameNetworking
// 6.59절).
namespace rocks::net {
namespace net_receiver_prefabs_detail {

// 서버의 prefab과 이쪽의 것이 다른 까닭이다. 같으면 비어 있다.
StringView WhyDiffers(const PrefabArchetype& archetype, const NetSpawnRequest& request) noexcept {
    const NetObjectOrigin& origin = request.origin;
    const usize roots = archetype.Roots().Size();
    if (archetype.NetLayout() != origin.layout) {
        return "its actors or components are not the same";
    }

    if (origin.root >= roots ||
        (!origin.removedRoots.IsEmpty() && origin.removedRoots.Last() >= roots)) {
        return "it has fewer actors here";
    }

    if ((roots > 1) == (origin.instance == Guid{})) {
        return "only one side has a single actor in it";
    }

    if (!origin.removed.IsEmpty() &&
        origin.removed.Last() > archetype.RootComponents(origin.root).Size()) {
        return "the actor has fewer components here";
    }

    if (archetype.NodeType(archetype.Roots()[origin.root]).type != request.type) {
        return "the actor has another class here";
    }

    return {};
}

// 서버에서 그 Actor가 갖는 Entity ID다.
Guid EntityOf(const PrefabArchetype& archetype, const NetObjectOrigin& origin) noexcept {
    const Guid local =
        DerivePrefabEntityId(origin.instance, archetype.NodeEntity(archetype.Roots()[origin.root]));
    return origin.levelInstance == Guid{}
               ? local
               : DeriveGuid(World::LevelInstanceEntityDomain, origin.levelInstance, local);
}

} // namespace net_receiver_prefabs_detail

Result<ObjectHandle> NetWorldReceiver::SpawnFromPrefab(const NetSpawnRequest& request) noexcept {
    using Spawned = Result<ObjectHandle>;
    const NetObjectOrigin& origin = request.origin;
    auto found = prefabs_->Find(origin.prefab);
    if (!found) {
        return Spawned::Failure(found.Error());
    }

    const PrefabArchetype& archetype = *found.Value();
    if (const StringView why = net_receiver_prefabs_detail::WhyDiffers(archetype, request);
        !why.IsEmpty()) {
        Log::Error(LogNetGame, "Prefab {Prefab} differs from the one on the server: {Why}",
                   origin.prefab, why);
        return Spawned::Failure(ErrorCode::TypeMismatch);
    }

    bool ownEntityId = false;
    if (origin.instance != Guid{}) {
        const Guid entity = net_receiver_prefabs_detail::EntityOf(archetype, origin);
        const ObjectHandle taken = world_.FindActorByEntityId(entity);
        if (!Find(taken).IsNull()) {
            // 서버에는 같은 ID가 둘일 수 없다. 앞의 것은 이미 없고 그 파괴가 곧 온다.
            return Spawned::Failure(ErrorCode::AlreadyExists);
        }

        ownEntityId = !taken.IsNull();
        if (ownEntityId) {
            Log::Debug(LogNetGame,
                       "Actor {Root} of prefab {Prefab} gets a new entity ID, because an actor "
                       "that no longer follows the server has {Entity}",
                       origin.root, origin.prefab, entity);
        }
    }

    omitted_.Clear();
    for (const uint32 removed : origin.removed) {
        if (auto added = omitted_.TryPushBack(static_cast<uint16>(removed)); !added) {
            return Spawned::Failure(added.Error());
        }
    }

    PrefabPartialSpawn partial;
    partial.roots = Span<const uint32>(&origin.root, 1);
    partial.omitted = omitted_.View();
    partial.removedRoots = origin.removedRoots;
    partial.ownEntityId = ownEntityId;
    partial.received = !origin.companion;
    SpawnPrefabParams params;
    params.level = world_.PersistentLevel();
    params.instanceGuid = origin.instance;
    params.levelInstanceGuid = origin.levelInstance;
    params.partial = &partial;
    AssetDiagnostic failure;
    auto spawned =
        SpawnPrefabArchetype(*prefabs_->Prefabs(), found.Value(), params, {}, nullptr, &failure);
    if (spawned && spawned.Value().actors.Size() == 1) {
        return Spawned::Success(spawned.Value().actors[0]);
    }

    // AlreadyExists는 위에서만 낸다. 여기서 나면 끝없이 기다리게 된다.
    const ErrorCode error = spawned ? ErrorCode::DependencyFailed : spawned.Error();
    if (error == ErrorCode::OutOfMemory || error == ErrorCode::Busy) {
        return Spawned::Failure(error);
    }

    // 에셋의 답과 콘텐츠가 다르다는 답은 위에서만 낸다. 여기서 난 것은 이쪽의 문제다.
    if (RememberFirst(toldNotSpawned_, origin.prefab)) {
        Log::Error(LogNetGame,
                   "Actor {Root} of prefab {Prefab} could not be spawned: {Error} ({Diagnostic}). "
                   "Further failures of this prefab are only in the Debug log",
                   origin.root, origin.prefab, ErrorCodeName(error),
                   AssetDiagnosticName(failure.code));
    }

    return Spawned::Failure(ErrorCode::DependencyFailed);
}

Result<void> NetWorldReceiver::ReadBaseParts(const NetSpawnRequest& request,
                                             ObjectHandle actor) noexcept {
    if (request.origin.IsNull()) {
        return types_.ReadBaseParts(world_, actor, baseParts_);
    }

    // 딸린 것은 자기와 자리뿐이다. component가 무엇을 복제하든 서버가 보내지 않는다.
    const Span<const PlacedNetPart> saved =
        request.origin.companion ? Span<const PlacedNetPart>() : world_.SavedNetParts(actor);
    return ReadNetPlacedParts(world_, types_, actor, saved, baseParts_);
}

} // namespace rocks::net
