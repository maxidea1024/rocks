#pragma once

#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Curves/TangentCurve.h>

namespace rocks {

class AnimationGraphInstance;
class CurveSet;

// 상태 기계의 번호가 없다는 뜻이다.
inline constexpr uint32 NoAnimationMachine = 0xffffffffu;

// 값 노드 하나를 계산할 때의 환경이다(AnimationValueContext의 인자). 계산기와 시험이 채운다.
struct AnimationValueFrame {
    // 그래프의 커브 표다.
    Span<const TangentCurve> curves;
    // 마지막으로 평가한 결과의 커브다. 없으면 nullptr이다.
    const CurveSet* poseCurves = nullptr;
    // 상태 값 노드가 읽는 인스턴스다(AnimationValueUpdate::instance).
    const AnimationGraphInstance* instance = nullptr;
    // 조건을 계산하는 중이면 그 조건을 가진 상태 기계다(AnimationGraphProgram::Machines의 번호).
    uint32 machine = NoAnimationMachine;
    // 노드의 상태다. 상태가 없는 노드면 nullptr이다.
    void* state = nullptr;
    // 흐른 시간(초)이다.
    double deltaSeconds = 0.0;
    // 앞 갱신에 이 노드를 계산하지 않았는지다. 처음도 참이다.
    bool restarted = true;
};

} // namespace rocks
