#pragma once

#include "ShowcasePicture.h"

#include <Gameplay/Camera/CameraDirector.h>

namespace sandbox {

// plume-sprites 레벨 검사가 남긴 화면 한 장과 그 프레임의 카메라다(Docs/Design/Plume/
// 10-Renderers/10.20-Pu6eSandboxScene.ko.md 10.20.4절). 판정이 효과 자리를 화면 좌표로 옮길 때
// 카메라를 쓴다. picture는 빌림이다(ScreenRenderer보다 오래 쓰지 않는다).
struct PlumeSpritesShot {
    ShowcasePicture picture;
    rocks::CameraView camera;
};

} // namespace sandbox
