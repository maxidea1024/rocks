#include "ChannelPortWorld.h"

#include "PlumePortWorld.h"

#include <Core/Error.h>
#include <EnginePlume/PlumeChannelAccessContext.h>
#include <EnginePlume/PlumeChannelSubsystem.h>
#include <EnginePlume/PlumeWorldSubsystem.h>
#include <Object/ObjectRefs.h>
#include <Plume/PlumeLimits.h>
#include <Plume/PlumeSystemInstance.h>
#include <World/World.h>
#include <World/WorldTypes.h>

// 효과 채널 포트의 World 쪽 도구다(Docs/Design/Plume/12-GameplayIntegration/
// 12.15-Pu11c1ChannelPorts.ko.md 12.15.4·12.15.8절).
namespace rocks {

namespace {

bool TickingWorld(WorldKind kind) noexcept {
    return kind == WorldKind::Game || kind == WorldKind::Tryout || kind == WorldKind::Preview;
}

} // namespace

PlumeChannelSubsystem* ChannelPortSubsystem(const PlumeSystemInstance& instance,
                                            bool tickingWorldsOnly) noexcept {
    World* world = PlumePortWorldOf(instance).world;
    if (world == nullptr || (tickingWorldsOnly && !TickingWorld(world->Kind()))) {
        return nullptr;
    }

    return world->GetSubsystem<PlumeChannelSubsystem>();
}

Result<PlumeChannelPortTarget> ChannelPortFind(const PlumeSystemInstance& instance,
                                               const ChannelPortLookup& lookup) noexcept {
    using Out = Result<PlumeChannelPortTarget>;
    if (lookup.channel.IsNull()) {
        return Out::Failure(ErrorCode::InvalidArgument);
    }

    const PlumePortWorld world = PlumePortWorldOf(instance);
    PlumeChannelSubsystem* channels = ChannelPortSubsystem(instance, lookup.tickingWorldsOnly);
    if (channels == nullptr) {
        return Out::Failure(ErrorCode::NotFound);
    }

    PlumeChannelAccessContext context;
    context.owner = WeakObjectRef<SceneComponent>(world.effectComponent);
    if (!lookup.ownerOnly) {
        context.location = lookup.location;
        context.overrideLocation = lookup.overrideLocation;
    }

    return channels->FindForPort(lookup.channel, context);
}

bool ChannelPortAlive(const PlumeSystemInstance& instance, const PlumeChannelPortTarget& target,
                      bool tickingWorldsOnly) noexcept {
    PlumeChannelSubsystem* channels = ChannelPortSubsystem(instance, tickingWorldsOnly);
    return channels != nullptr && channels->ResolveData(target.handler, target.data).IsOk();
}

Vec3d ChannelPortOrigin(const PlumeSystemInstance& instance) noexcept {
    return Vec3d(instance.LwcTile()) * static_cast<double>(PlumeLwcTileSize);
}

uint32 ChannelReadFirstPhase(PlumeChannelWritePhase finalPhase) noexcept {
    return PlumeNextPhaseAfter(static_cast<TickPhase>(static_cast<uint32>(finalPhase)));
}

uint32 ChannelWriteLastPhase(PlumeChannelWritePhase finalPhase) noexcept {
    uint32 last = PlumePrePhysicsPhase;
    for (uint32 phase = PlumePrePhysicsPhase; phase < PlumePhaseCount; ++phase) {
        if (static_cast<uint32>(PlumePhaseTickPhase(phase)) <= static_cast<uint32>(finalPhase)) {
            last = phase;
        }
    }

    return last;
}

} // namespace rocks
