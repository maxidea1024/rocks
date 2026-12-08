#pragma once

#include <Base/Types.h>

namespace rocks {

// view에 실리는 렌즈(DOF) 값이다(UE FPostProcessSettings의 DOF 덮기 일곱 — 37.11.5절). 덮기 표지가
// 거짓인 값은 장면 후처리 값을 쓴다는 뜻이다. 그리기는 렌더러 몫이다(A24). 거리는 cm, 센서 폭은
// mm다.
struct CameraLensView {
    bool overrideFstop = false;
    double fstop = 0.0;
    bool overrideMinFstop = false;
    double minFstop = 0.0;
    bool overrideBladeCount = false;
    int32 bladeCount = 0;
    bool overrideFocalDistance = false;
    double focalDistance = 0.0;
    bool overrideSensorWidth = false;
    double sensorWidth = 0.0;
    bool overrideSqueezeFactor = false;
    double squeezeFactor = 0.0;
    bool overrideAspectRatioScalar = false;
    double aspectRatioScalar = 0.0;
};

} // namespace rocks
