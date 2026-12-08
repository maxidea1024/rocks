#pragma once

#include <Core/Math/Rotator.h>
#include <Gameplay/Camera/Shakes/CameraShakePlaySpace.h>

namespace rocks {

// camera shake 시작 인자다(UE FAddCameraShakeParams — Docs/Design/EngineRuntime 37.8.5절).
// scale은 결과 배율, userPlaySpaceRotation은 playSpace가 UserDefined일 때만 쓴다.
// overrideDuration이면 패턴 길이 대신 duration(초)을 쓴다(UE DurationOverride).
struct CameraShakeStartParams {
    double scale = 1.0;
    CameraShakePlaySpace playSpace = CameraShakePlaySpace::CameraLocal;
    Rotator<double> userPlaySpaceRotation;
    bool overrideDuration = false;
    double duration = 0.0;
};

} // namespace rocks
