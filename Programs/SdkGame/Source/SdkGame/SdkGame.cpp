#include <SdkGame.h>

#include <EnginePlume/EffectActor.generated.h>
#include <EnginePlume/EffectActor.h>
#include <EnginePlume/EffectComponent.generated.h>
#include <EnginePlume/EffectComponent.h>
#include <Gameplay/GameDirector.generated.h>
#include <Gameplay/GameDirector.h>
#include <MotionWarpingWorld/MotionWarpingComponent.generated.h>
#include <MotionWarpingWorld/MotionWarpingComponent.h>
#include <World/Actor.generated.h>
#include <World/World.h>

namespace {

using namespace rocks;

// Spawns the player start and an actor with a Plume and a motion warping component. The engine
// reports a failure and stops, so the exit code is not 0.
Result<void> PopulateMap(World& world, PreparedLevel*, void* context) noexcept {
    auto start = world.SpawnActor<PlayerStart>(SpawnParams::At(Transform::Identity()));
    if (!start) {
        return Result<void>::Failure(start.Error());
    }
    auto actor = world.SpawnActor<EffectActor>(SpawnParams::At(Transform::Identity()));
    if (!actor) {
        return Result<void>::Failure(actor.Error());
    }
    auto effect = world.AddComponent<EffectComponent>(actor.Value());
    if (!effect) {
        return Result<void>::Failure(effect.Error());
    }
    auto warping = world.AddComponent<MotionWarpingComponent>(actor.Value());
    if (!warping) {
        return Result<void>::Failure(warping.Error());
    }
    *static_cast<bool*>(context) = true;
    return Result<void>::Success();
}

} // namespace

namespace sdkgame {

rocks::Result<void> ConfigureGame(rocks::GameInstanceConfig& game, void* populated) noexcept {
    game.defaultMap = MapDesc{};
    game.defaultMap.name = "SdkGame";
    game.defaultMap.populate = &PopulateMap;
    game.defaultMap.populateContext = populated;
    return Result<void>::Success();
}

} // namespace sdkgame
