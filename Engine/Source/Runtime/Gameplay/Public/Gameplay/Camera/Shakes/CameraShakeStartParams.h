#pragma once

#include <Core/Math/Rotator.h>
#include <Gameplay/Camera/Shakes/CameraShakePlaySpace.h>
#include <Object/ObjectHandle.h>

namespace rocks {

// camera shake 시작 인자다(UE FAddCameraShakeParams — Docs/Design/EngineRuntime 37.8.5절).
// scale은 결과 배율, userPlaySpaceRotation은 playSpace가 UserDefined일 때만 쓴다.
// overrideDuration이면 패턴 길이 대신 duration(초)을 쓴다(UE DurationOverride). source는 shake 원천
// Component(CameraShakeSourceComponent)다 — 있으면 갱신마다 그 거리 감쇠를 곱한다(UE
// SourceComponent, 37.12.3절).
struct CameraShakeStartParams {
    double scale = 1.0;
    CameraShakePlaySpace playSpace = CameraShakePlaySpace::CameraLocal;
    Rotator<double> userPlaySpaceRotation;
    bool overrideDuration = false;
    double duration = 0.0;
    ObjectHandle source;
};

} // namespace rocks
