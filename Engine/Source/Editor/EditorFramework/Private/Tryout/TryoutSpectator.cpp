#include "TryoutSpectator.h"

#include <EditorFramework/Shell/TryoutViewports.h>
#include <Gameplay/GameDirector.generated.h>
#include <Gameplay/GameDirector.h>
#include <Gameplay/GameInstance.generated.h>
#include <Gameplay/GameInstanceClient.h>
#include <Gameplay/GameplayWorldSubsystem.h>
#include <Gameplay/LocalPlayer.generated.h>
#include <World/World.h>

namespace rocks::editor {

bool StartTryoutSpectator(GameInstanceClient& client, const TryoutViewPoint& at) noexcept {
    World* world = nullptr;
    ObjectHandle controller;
    (void)client.WithInstance([&world, &controller](GameInstance& instance) noexcept {
        world = instance.CurrentWorld();
        (void)instance.WithLocalPlayer(instance.LocalPlayerAt(0),
                                       [&controller](LocalPlayer& player) noexcept {
                                           controller = player.PlayerControllerHandle();
                                       });
    });
    if (world == nullptr || controller.IsNull()) {
        return false;
    }

    const auto* gameplay = world->GetSubsystem<GameplayWorldSubsystem>();
    if (gameplay == nullptr) {
        return false;
    }

    auto started = world->With<GameDirector>(
        gameplay->Director(), [&controller, &at](GameDirector& director) noexcept {
            if (!director.MustSpectate(controller)) {
                return false;
            }

            director.StartSpectatorAt(controller, at.location, at.rotation);
            return true;
        });
    return started && started.Value();
}

} // namespace rocks::editor
