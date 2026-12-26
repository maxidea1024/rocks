#include "NetUntouchedCheck.h"

#include "NetGameLog.h"
#include "NetReplicatedTypes.h"
#include "NetTold.h"

#include <Core/Move.h>
#include <NetBase/NetMemory.h>
#include <NetReplication/NetClientReplication.h>
#include <NetReplication/NetTypeNames.h>
#include <Object/ObjectRegistry.h>
#include <World/World.h>

namespace rocks::net {

NetUntouchedCheck::NetUntouchedCheck(World& world, NetReplicatedTypes& types) noexcept
    : world_(world), types_(types), kept_(NetAllocator()), waiting_(NetAllocator()),
      told_(NetAllocator()) {
}

void NetUntouchedCheck::Keep(ObjectHandle actor) noexcept {
    auto values = UniquePtr<NetPlacedValues>::TryMake(NetAllocator());
    if (values && values.Value()->TryKeep(world_, types_, actor, world_.SavedNetParts(actor))) {
        (void)kept_.InsertOrAssign(actor, Move(values.Value()));
    }
}

void NetUntouchedCheck::NoteBound(ObjectHandle actor, NetObjectId id) noexcept {
    if (kept_.Contains(actor) &&
        !waiting_.TryPushBack(Waiting{.actor = actor, .id = id, .sinceNs = 0})) {
        Forget(actor);
    }
}

void NetUntouchedCheck::Forget(ObjectHandle actor) noexcept {
    (void)kept_.Erase(actor);
}

void NetUntouchedCheck::Update(const NetClientReplication& replication, uint64 nowNs) noexcept {
    usize kept = 0;
    for (usize at = 0; at < waiting_.Size(); ++at) {
        Waiting entry = waiting_[at];
        const UniquePtr<NetPlacedValues>* values = kept_.Find(entry.actor);
        if (values == nullptr) {
            continue; // 그사이 없어졌거나 앞에서 끝냈다
        }

        entry.sinceNs = entry.sinceNs == 0 ? nowNs : entry.sinceNs;
        const bool sameObject = replication.Find(entry.id) == entry.actor;
        const bool quiet = sameObject && replication.IsAsPlaced(entry.id);
        if (quiet && nowNs - entry.sinceNs < QuietNs) {
            waiting_[kept] = entry;
            ++kept;
            continue;
        }

        if (quiet) {
            Report((*values)->FindLocalChange(world_, types_));
        }

        // 받은 값이 있으면 서버의 것을 따른다. 어느 쪽이든 한 번만 본다.
        (void)kept_.Erase(entry.actor);
    }

    (void)waiting_.TryResize(kept); // 줄이기만 한다
}

void NetUntouchedCheck::Report(const NetPlacedChange& change) noexcept {
    if (change.touch == NetTouch::None) {
        return;
    }

    const auto type = world_.Objects().AcquireType(world_.Access(), change.object);
    if (!type ||
        !RememberFirst(
            told_, Told{.type = type.Value().Id(), .field = change.field, .touch = change.touch})) {
        return;
    }

    if (change.touch == NetTouch::Value) {
        Log::Warning(LogNetGame,
                     "{Type}.{Field} is not the value saved in the level, and the server has sent "
                     "nothing for {Seconds} seconds, so it still has the saved value. Something "
                     "changed it on this client only, for example OnAwake",
                     NetTypeName(type.Value()), change.fieldName, QuietNs / uint64{1'000'000'000});
    } else {
        Log::Warning(LogNetGame,
                     "A placed {Type} is not as it was saved ({Why}), and the server has sent "
                     "nothing for {Seconds} seconds, so it has not changed there. Something "
                     "changed it on this client only, for example OnAwake",
                     NetTypeName(type.Value()), NetTouchText(change.touch),
                     QuietNs / uint64{1'000'000'000});
    }
}

} // namespace rocks::net
