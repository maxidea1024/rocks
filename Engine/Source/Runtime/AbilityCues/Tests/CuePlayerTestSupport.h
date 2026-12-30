#pragma once

#include "CuePlayTestSupport.h"

#include <Gameplay/Camera/CameraDirector.generated.h>
#include <Gameplay/Camera/CameraDirector.h>
#include <Gameplay/Camera/Shakes/CameraShakeModifier.h>
#include <Gameplay/GameplayWorldSubsystem.h>
#include <Gameplay/Pawn.generated.h>
#include <Gameplay/Pawn.h>
#include <Gameplay/PlayerController.generated.h>
#include <Gameplay/PlayerController.h>

// 플레이어의 화면과 패드에 내는 연출 시험의 환경이다(Docs/Design/Abilities 8.4절).
namespace rocks::ability_test {

// 카메라를 갱신하는 World다. GameplayWorldSubsystem이 프레임마다 흔들림을 흘린다.
struct CameraCueScene : CuePlayScene {
    explicit CameraCueScene(
        const WorldSubsystemType& gameplay = GameplayWorldSubsystem::Type()) noexcept
        : CuePlayScene(WorldKind::Game, Span<const WorldSubsystemType>(&gameplay, 1)) {
    }
};

// 능력 컴포넌트가 있는 Pawn을 조종하는 플레이어 하나다. scene의 World가 끝날 때까지 쓴다.
struct CuePlayer {
    // Pawn은 location에 있다.
    CuePlayer(CuePlayScene& owner, const Vec3d& location) noexcept : scene(owner) {
        World& world = *scene.world.world;
        const auto spawned = world.SpawnActor<PlayerController>();
        const auto body = world.SpawnActor<Pawn>();
        if (!spawned || !body) {
            platform::Fatal("Test player could not be spawned");
        }

        controller = spawned.Value();
        pawn = body.Value();
        (void)scene.PlaceAt(pawn, location);
        if (!Player().Possess(pawn)) {
            platform::Fatal("Test player could not possess its pawn");
        }

        component = scene.world.Give(pawn);
    }

    PlayerController& Player() const noexcept {
        return scene.world.Get<PlayerController>(controller);
    }

    // 다른 컴퓨터의 사람이 조종하는 것으로 바꾼다.
    void MakeRemote() const noexcept {
        Player().SetRemotePlayer({});
    }

    // 이 플레이어의 카메라에 걸린 흔들림이다.
    const CameraShakeModifier& Shakes() const noexcept {
        const CameraShakeModifier* const shakes =
            scene.world.Get<CameraDirector>(Player().CameraDirectorHandle()).ShakeModifier();
        if (shakes == nullptr) {
            platform::Fatal("Test player has no camera shakes");
        }

        return *shakes;
    }

    CuePlayScene& scene;
    ObjectHandle controller;
    ObjectHandle pawn;
    ObjectHandle component;
};

} // namespace rocks::ability_test
