#pragma once

#include <Curves/CurveTypes.h>

namespace rocks::ui {

// 키의 보간과 접선이다(UE FKeyAttributes가 모두 찬 값). 접선은 시간당 값 변화이고 가중치는
// 시간·값 평면의 길이다.
struct CurveKeyShape {
    CurveInterp interp = CurveInterp::Cubic;
    CurveTangentMode tangentMode = CurveTangentMode::Auto;
    CurveTangentWeight tangentWeight = CurveTangentWeight::None;
    float arriveTangent = 0;
    float leaveTangent = 0;
    float arriveWeight = 0;
    float leaveWeight = 0;

    friend bool operator==(const CurveKeyShape&, const CurveKeyShape&) noexcept = default;
};

} // namespace rocks::ui
