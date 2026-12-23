#pragma once

#include <Gameplay/Camera/CameraDirector.h>
#include <World/World.h>

namespace sandbox {

struct LocalView {
    rocks::CameraView camera;
    // 다른 view target으로 넘어가는 중인가다. 이때 카메라의 이동은 실제 움직임이 아니다.
    bool blending = false;
};

// 첫 로컬 플레이어가 보는 화면이다(UE GetPlayerViewPoint — CameraDirector의 마지막 결과라 view
// target과 전환이 반영된다). 듣는 점(AudioWorldSubsystem::SetListener)과 소리의 거리 계산이 쓴다.
// 로컬 PlayerController나 그 CameraDirector가 아직 없으면 거짓이고 view를 바꾸지 않는다.
bool FindLocalView(rocks::World& world, LocalView& view) noexcept;

} // namespace sandbox
