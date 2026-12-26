#include "CameraShakeCueRuntime.h"

#include "FindLocalPlayer.h"

#include <AbilityCues/CuePlayContext.h>
#include <Core/Math/Vector3.h>
#include <Gameplay/Camera/CameraDirector.generated.h>
#include <Gameplay/Camera/CameraDirector.h>
#include <Gameplay/PlayerController.generated.h>
#include <Gameplay/GameplayWorldSubsystem.h>
#include <Gameplay/PlayerController.h>
#include <World/Actor.generated.h>
#include <World/Actor.h>
#include <World/World.h>

namespace rocks::detail {

namespace {

// 이 컴퓨터의 플레이어가 조종하는 Pawn의 위치다. player가 그런 PlayerController가 아니면 없다.
Optional<Vec3d> PawnLocationOf(World& world, ObjectHandle player) noexcept {
    const auto pawn =
        world.With<PlayerController>(player, [](const PlayerController& found) noexcept {
            return found.IsLocalController() ? found.PawnHandle() : ObjectHandle{};
        });
    if (!pawn || pawn.Value().IsNull()) {
        return {};
    }

    const auto location = world.With<Actor>(
        pawn.Value(), [](const Actor& found) noexcept { return found.ActorLocation(); });
    return location ? Optional<Vec3d>(location.Value()) : Optional<Vec3d>();
}

} // namespace

Result<void> CameraShakeCueRuntime::Play(CuePlayContext& context) const noexcept {
    World& world = context.GetWorld();
    const double strength = strength_.At(context.Magnitude());
    if (!reach_.HasValue()) {
        return Shake(context, FindLocalPlayer(world, context.Target()), strength);
    }

    // 이 Subsystem이 없는 World는 카메라를 갱신하지 않는다.
    const auto* const gameplay = world.GetSubsystem<GameplayWorldSubsystem>();
    if (gameplay == nullptr) {
        return Result<void>::Success();
    }

    Result<void> done = Result<void>::Success();
    const Vec3d center = context.Place().transform.translation;
    for (const ObjectHandle controller : gameplay->Controllers()) {
        const Optional<Vec3d> pawn = PawnLocationOf(world, controller);
        if (!pawn.HasValue()) {
            continue;
        }

        const double reached = reach_.Value().ScaleAt((pawn.Value() - center).Length());
        auto shaken = Shake(context, controller, strength * reached);
        if (!shaken && done) {
            done = Move(shaken);
        }
    }

    return done;
}

Result<void> CameraShakeCueRuntime::Shake(CuePlayContext& context, ObjectHandle player,
                                          double scale) const noexcept {
    World& world = context.GetWorld();
    const auto director =
        world.With<PlayerController>(player, [](const PlayerController& found) noexcept {
            return found.CameraDirectorHandle();
        });
    if (!director || director.Value().IsNull() || scale <= 0.0) {
        return Result<void>::Success();
    }

    CameraShakeStartParams params;
    params.scale = scale;
    params.playSpace = playSpace_;
    const ObjectHandle camera = director.Value();
    const auto started = world.With<CameraDirector>(camera, [&](CameraDirector& found) noexcept {
        return found.StartCameraShake(shake_, params);
    });
    if (!started) {
        return Result<void>::Failure(started.Error());
    }

    if (!context.IsLoop()) {
        return Result<void>::Success();
    }

    return context.StopWith([camera, shake = started.Value()](World& at) noexcept {
        (void)at.With<CameraDirector>(camera, [shake](CameraDirector& found) noexcept {
            found.StopCameraShake(shake, false);
        });
    });
}

} // namespace rocks::detail
