#pragma once

#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Curves/TangentCurve.h>

namespace rocks {

class CurveSet;

// 값 노드 하나를 계산할 때의 환경이다(AnimationValueContext의 인자). 계산기와 시험이 채운다.
struct AnimationValueFrame {
    // 그래프의 커브 표다.
    Span<const TangentCurve> curves;
    // 마지막으로 평가한 결과의 커브다. 없으면 nullptr이다.
    const CurveSet* poseCurves = nullptr;
    // 노드의 상태다. 상태가 없는 노드면 nullptr이다.
    void* state = nullptr;
    // 흐른 시간(초)이다.
    double deltaSeconds = 0.0;
    // 앞 갱신에 이 노드를 계산하지 않았는지다. 처음도 참이다.
    bool restarted = true;
};

} // namespace rocks
