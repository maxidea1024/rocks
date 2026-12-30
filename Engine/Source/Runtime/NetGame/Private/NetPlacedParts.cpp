#include "NetPlacedParts.h"

#include "NetReplicatedTypes.h"

#include <Core/Hash/TypeHash.h>
#include <NetGame/NetTransform.generated.h>
#include <World/Actor.generated.h>
#include <World/World.h>

namespace rocks::net {
namespace {

// HashCombine과 Hash<Guid>에는 seed가 없고 폭이 64 bit로 고정이라 다른 컴퓨터에서도 값이 같다.
uint64 HashPlaced(uint64 hash, const PlacedNetActor& placed,
                  Span<const PlacedNetPart> parts) noexcept {
    hash = HashCombine(hash, Hash<TypeId>{}(placed.type));
    hash = HashCombine(hash, placed.componentCount);
    hash = HashCombine(hash, placed.componentTypes);
    hash = HashCombine(hash, placed.replicateTransform ? 1u : 0u);
    hash = HashCombine(hash, parts.Size());
    for (const PlacedNetPart& part : parts) {
        const uint32 flags = (part.replicated ? 1u : 0u) | (part.ownFields ? 2u : 0u) |
                             (part.replicateTransform ? 4u : 0u);
        hash = HashCombine(hash, Hash<TypeId>{}(part.type));
        hash = HashCombine(hash, uint64{part.placedIndex} << 8 | flags);
    }

    return hash;
}

NetLevelPlace PlaceOf(const Transform& transform) noexcept {
    return NetLevelPlace{
        .location = {transform.translation.x, transform.translation.y, transform.translation.z},
        .rotation = {transform.rotation.x, transform.rotation.y, transform.rotation.z,
                     transform.rotation.w},
        .scale = {transform.scale.x, transform.scale.y, transform.scale.z}};
}

} // namespace

NetLevelFacts ReadNetLevel(const World& world, ObjectHandle level) noexcept {
    NetLevelFacts facts;
    facts.key = world.GetLevelNetKey(level);
    facts.rosterHash = HashNetRoster(world, level);
    const auto instance = world.GetLevelInstanceGuid(level);
    const auto place = world.GetLevelTransform(level);
    facts.placed = instance && instance.Value() != Guid{};
    if (facts.placed && place) {
        facts.place = PlaceOf(place.Value());
    }

    facts.persistent = level == world.MainLevel();
    return facts;
}

uint64 HashNetRoster(const World& world, ObjectHandle level) noexcept {
    const Span<const PlacedNetPart> parts = world.PlacedNetParts(level);
    uint64 hash = 0;
    for (const PlacedNetActor& placed : world.PlacedNetActors(level)) {
        hash = HashCombine(hash, Hash<Guid>{}(placed.entity));
        hash = HashPlaced(hash, placed, parts.Slice(placed.firstPart, placed.partCount));
    }

    return hash;
}

uint64 HashNetPlacedParts(const World& world, ObjectHandle actor, TypeId type) noexcept {
    // 복제할 것이 없는 구성은 적어 두지 않는다. 두 쪽이 같은 규칙이라 함께 없다.
    const PlacedNetActor* saved = world.FindSavedNetActor(actor);
    return saved != nullptr ? HashPlaced(1, *saved, world.SavedNetParts(actor))
                            : HashCombine(0, Hash<TypeId>{}(type));
}

Result<void> ReadNetPlacedParts(World& world, const NetReplicatedTypes& types, ObjectHandle actor,
                                Span<const PlacedNetPart> saved,
                                Array<NetBasePart>& parts) noexcept {
    parts.Clear();
    if (auto added = parts.TryPushBack(NetBasePart{.type = ObjectTypeIdOf<NetTransform>()});
        !added) {
        return added;
    }

    for (const PlacedNetPart& entry : saved) {
        if (!entry.ownFields || !types.Contains(entry.type)) {
            continue;
        }

        NetBasePart part{.type = entry.type};
        auto state = world.GetComponentState(entry.component);
        if (state && state.Value() != ComponentState::PendingDestroy &&
            world.GetOwningActor(entry.component) == actor) {
            part.object = entry.component;
        }

        if (auto added = parts.TryPushBack(part); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

bool HasTooManyPlacedParts(World& world, ObjectHandle actor) noexcept {
    auto many = world.With<Actor>(actor, [&](Actor& value) noexcept {
        for (const ObjectHandle component : value.Components()) {
            if (world.GetPlacedIndex(component) > NetPlacement::MaxDeclared) {
                return true;
            }
        }

        return false;
    });
    return many && many.Value();
}

} // namespace rocks::net
