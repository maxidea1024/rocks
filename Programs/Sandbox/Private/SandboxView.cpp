#include "SandboxView.h"

#include <Gameplay/Camera/CameraDirector.generated.h>
#include <Gameplay/Controller.generated.h>
#include <Gameplay/GameplayWorldSubsystem.h>
#include <Gameplay/PlayerController.generated.h>
#include <Gameplay/PlayerController.h>

namespace sandbox {

bool FindLocalView(rocks::World& world, LocalView& view) noexcept {
    const auto* gameplay = world.GetSubsystem<rocks::GameplayWorldSubsystem>();
    if (gameplay == nullptr) {
        return false;
    }

    for (const rocks::ObjectHandle controller : gameplay->Controllers()) {
        auto director = world.With<rocks::PlayerController>(
            controller, [](rocks::PlayerController& player) noexcept {
                return player.IsLocalPlayerController() ? player.CameraDirectorHandle()
                                                        : rocks::ObjectHandle{};
            });
        if (!director || director.Value().IsNull()) {
            continue;
        }

        return world
            .With<rocks::CameraDirector>(director.Value(),
                                         [&view](rocks::CameraDirector& camera) noexcept {
                                             view.camera = camera.View();
                                             view.blending = camera.IsBlending();
                                         })
            .IsOk();
    }

    return false;
}

} // namespace sandbox
