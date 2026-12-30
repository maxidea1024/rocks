#pragma once

#include <Core/Containers/Array.h>
#include <Core/Math/Color.h>
#include <Core/Result.h>
#include <Gameplay/Camera/CameraDirector.h>
#include <World/PostProcess/PostProcessVolumeBlending.h>

namespace rocks {

class GameInstanceClient;

// 화면을 그릴 때 쓰는 플레이어 카메라 값이다(FindPlayerCamera가 채운다).
struct PlayerCamera {
    // 화면용 시점이다(CameraDirector::OutputView).
    CameraView view;
    // 화면 전체에 겹치는 카메라 fade다. a가 양이고 0이면 없다. 화면용 시점(디버그 카메라)이면
    // 게임 카메라의 fade를 싣지 않는다(UE ULocalPlayer::CalcSceneViewInitOptions).
    LinearColor fade{0.0f, 0.0f, 0.0f, 0.0f};
    // 거리로 고르는 그리기의 거리 배율이다(CameraDirector::LodDistanceFactor).
    double lodDistanceFactor = 1.0;
};

// 첫 LocalPlayer의 화면용 카메라를 읽는다. 게임 화면을 그리는 호스트(Sandbox, Rocks Strata
// Tryout)가 프레임마다 부른다. GameInstance, 지금 World, LocalPlayer, PlayerController,
// CameraDirector 가운데 하나라도 없으면 거짓이고 camera는 그대로다.
//
// postLayers가 null이 아니면 비운 뒤 카메라 쪽 후처리 층을 순서대로 담는다. 층은 World가 다음에
// 진행할 때까지만 유효하다. 오류: 층을 담을 메모리가 없음(그때도 camera는 채우고 층은 비운다).
//
// 사용 예:
//   PlayerCamera camera;
//   Array<PostProcessLayer> layers(allocator);
//   if (auto found = FindPlayerCamera(client, camera, &layers); found && found.Value()) {
//       view.cameraLocation = camera.view.location;
//   }
//
// 스레드: 엔진 게임 스레드에서, World Tick 밖에서 부른다.
ROCKS_GAMEPLAY_API Result<bool>
FindPlayerCamera(GameInstanceClient& client, PlayerCamera& camera,
                 Array<PostProcessLayer>* postLayers = nullptr) noexcept;

} // namespace rocks
