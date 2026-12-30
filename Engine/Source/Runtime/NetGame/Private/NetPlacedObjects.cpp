#include "NetPlacedObjects.h"

#include <Core/Hash/TypeHash.h>
#include <Object/ObjectRegistry.h>
#include <World/World.h>

namespace rocks::net {

NetPlacedObjects::NetPlacedObjects(World& world) noexcept : world_(world) {
}

Result<NetPlacedName> NetPlacedObjects::Describe(ObjectHandle object) noexcept {
    using Described = Result<NetPlacedName>;
    const ObjectHandle actor = world_.GetOwningActor(object);
    const uint32 index = actor == object ? 0 : world_.GetPlacedIndex(object);
    if (!IsHere(actor) || (actor != object && index == 0) || world_.IsPendingDestroy(object) ||
        world_.IsActorGoneOnClients(actor)) {
        return Described::Success(NetPlacedName{});
    }

    const auto layout = LayoutOf(actor, object);
    if (!layout) {
        return Described::Failure(layout.Error());
    }

    if (layout.Value() == 0) {
        return Described::Success(NetPlacedName{});
    }

    return Described::Success(NetPlacedName{
        .entity = world_.GetEntityId(actor), .index = index, .layout = layout.Value()});
}

Result<NetPlacedLookup> NetPlacedObjects::Find(const NetPlacedName& name) noexcept {
    using Found = Result<NetPlacedLookup>;
    const ObjectHandle actor = world_.FindActorByEntityId(name.entity);
    if (!IsHere(actor)) {
        return Found::Success(NetPlacedLookup{});
    }

    const ObjectHandle object =
        name.index == 0 ? actor
                        : world_.FindPlacedComponent(actor, static_cast<uint16>(name.index));
    if (object.IsNull() || world_.IsPendingDestroy(object)) {
        return Found::Success(NetPlacedLookup{});
    }

    const auto layout = LayoutOf(actor, object);
    if (!layout) {
        return Found::Failure(layout.Error());
    }

    if (layout.Value() == 0) {
        return Found::Success(NetPlacedLookup{});
    }

    const bool same = layout.Value() == name.layout;
    return Found::Success(
        NetPlacedLookup{.object = same ? object : ObjectHandle{}, .layoutDiffers = !same});
}

bool NetPlacedObjects::IsEnded(ObjectHandle object) const noexcept {
    const ObjectHandle actor = world_.GetOwningActor(object);
    return !actor.IsNull() && (world_.IsPendingDestroy(actor) || world_.IsPendingDestroy(object) ||
                               world_.IsActorGoneOnClients(actor));
}

Guid NetPlacedObjects::LevelKeyOf(ObjectHandle object) const noexcept {
    const ObjectHandle actor = world_.GetOwningActor(object);
    if (!world_.IsActorPlacedInNetLevel(actor)) {
        return Guid{};
    }

    const auto level = world_.GetActorLevel(actor);
    return level ? world_.GetLevelNetKey(level.Value()) : Guid{};
}

uint64 NetPlacedObjects::Revision() const noexcept {
    return world_.PlacedRevision();
}

bool NetPlacedObjects::IsHere(ObjectHandle actor) const noexcept {
    if (!world_.IsActorPlacedInNetLevel(actor) || world_.IsPendingDestroy(actor)) {
        return false;
    }

    const auto level = world_.GetActorLevel(actor);
    return level && world_.IsLevelAdoptionFinished(level.Value());
}

Result<uint32> NetPlacedObjects::LayoutOf(ObjectHandle actor, ObjectHandle object) noexcept {
    if (actor != object) {
        return Result<uint32>::Success(world_.GetPlacedLayout(object));
    }

    const auto type = world_.Objects().AcquireType(world_.Access(), actor);
    if (!type) {
        return type.Error() == ErrorCode::OutOfMemory || type.Error() == ErrorCode::Busy
                   ? Result<uint32>::Failure(ErrorCode::OutOfMemory)
                   : Result<uint32>::Success(0);
    }

    // Hash<Guid>에는 seed가 없어 다른 컴퓨터에서도 값이 같다.
    const uint64 hash = Hash<TypeId>{}(type.Value().Id());
    const auto folded = static_cast<uint32>(hash ^ hash >> 32);
    return Result<uint32>::Success(folded != 0 ? folded : 1);
}

} // namespace rocks::net
