#include <Gameplay/Camera/PlayerCamera.h>

#include <Core/Math/MathUtility.h>
#include <Gameplay/Camera/CameraDirector.generated.h>
#include <Gameplay/Camera/CameraDirector.h>
#include <Gameplay/GameInstance.generated.h>
#include <Gameplay/GameInstanceClient.h>
#include <Gameplay/LocalPlayer.generated.h>
#include <Gameplay/LocalPlayer.h>
#include <Gameplay/PlayerController.generated.h>
#include <Gameplay/PlayerController.h>

namespace rocks {

namespace {

// director의 값을 읽는다. 후처리 층만 실패할 수 있다.
Result<void> ReadDirector(const CameraDirector& director, PlayerCamera& camera,
                          Array<PostProcessLayer>* postLayers) noexcept {
    camera.view = director.OutputView();
    camera.lodDistanceFactor = director.LodDistanceFactor();
    camera.fade = LinearColor(0.0f, 0.0f, 0.0f, 0.0f);
    if (director.FadeEnabled() && !director.HasOutputOverride()) {
        camera.fade = director.FadeColor();
        camera.fade.a = static_cast<float>(math::Clamp(director.FadeAmount(), 0.0, 1.0));
    }

    if (postLayers == nullptr) {
        return Result<void>::Success();
    }

    auto collected = director.CollectPostProcessLayers(*postLayers);
    if (!collected) {
        postLayers->Clear();
    }

    return collected;
}

} // namespace

Result<bool> FindPlayerCamera(GameInstanceClient& client, PlayerCamera& camera,
                              Array<PostProcessLayer>* postLayers) noexcept {
    if (postLayers != nullptr) {
        postLayers->Clear();
    }

    bool found = false;
    Result<void> read = Result<void>::Success();
    (void)client.WithInstance([&](GameInstance& instance) noexcept {
        World* world = instance.CurrentWorld();
        if (world == nullptr || instance.LocalPlayerCount() == 0) {
            return;
        }

        ObjectHandle controller;
        (void)instance.WithLocalPlayer(instance.LocalPlayerAt(0),
                                       [&controller](LocalPlayer& player) noexcept {
                                           controller = player.PlayerControllerHandle();
                                       });
        ObjectHandle director;
        (void)world->With<PlayerController>(controller,
                                            [&director](PlayerController& player) noexcept {
                                                director = player.CameraDirectorHandle();
                                            });
        (void)world->With<CameraDirector>(director, [&](CameraDirector& value) noexcept {
            found = true;
            read = ReadDirector(value, camera, postLayers);
        });
    });
    if (!read) {
        return Result<bool>::Failure(read.Error());
    }

    return Result<bool>::Success(found);
}

} // namespace rocks
