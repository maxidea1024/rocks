#include "NetUntouchedCheck.h"

#include "NetGameLog.h"
#include "NetReplicatedTypes.h"
#include "NetTold.h"

#include <Core/Move.h>
#include <NetBase/NetMemory.h>
#include <NetReplication/NetTypeNames.h>
#include <Object/ObjectRegistry.h>
#include <World/World.h>

namespace rocks::net {

NetUntouchedCheck::NetUntouchedCheck(World& world, NetReplicatedTypes& types) noexcept
    : world_(world), types_(types), kept_(NetAllocator()), told_(NetAllocator()) {
}

void NetUntouchedCheck::Keep(ObjectHandle actor) noexcept {
    auto values = UniquePtr<NetPlacedValues>::TryMake(NetAllocator());
    if (values && values.Value()->TryKeep(world_, types_, actor, world_.SavedNetParts(actor))) {
        (void)kept_.InsertOrAssign(actor, Move(values.Value()));
    }
}

void NetUntouchedCheck::OnBound(ObjectHandle actor, bool asSaved) noexcept {
    const UniquePtr<NetPlacedValues>* values = asSaved ? kept_.Find(actor) : nullptr;
    if (values != nullptr) {
        (*values)->VisitLocalChanges(
            world_, types_,
            [](void* user, const NetPlacedChange& change) noexcept {
                static_cast<NetUntouchedCheck*>(user)->Report(change);
            },
            this);
    }

    Forget(actor);
}

void NetUntouchedCheck::Forget(ObjectHandle actor) noexcept {
    (void)kept_.Erase(actor);
}

void NetUntouchedCheck::Report(const NetPlacedChange& change) noexcept {
    const auto type = world_.Objects().AcquireType(world_.Access(), change.object);
    if (!type ||
        !RememberFirst(
            told_, Told{.type = type.Value().Id(), .field = change.field, .touch = change.touch})) {
        return;
    }

    if (change.touch == NetTouch::Value) {
        Log::Warning(LogNetGame,
                     "{Type}.{Field} is not the value saved in the level, but it still is on the "
                     "server, which therefore sends nothing. Something changed it on this client "
                     "only, for example OnAwake",
                     NetTypeName(type.Value()), change.fieldName);
    } else {
        Log::Warning(LogNetGame,
                     "A placed {Type} is not as it was saved ({Why}), but it still is on the "
                     "server, which therefore sends nothing. Something changed it on this client "
                     "only, for example OnAwake",
                     NetTypeName(type.Value()), NetTouchText(change.touch));
    }
}

} // namespace rocks::net
