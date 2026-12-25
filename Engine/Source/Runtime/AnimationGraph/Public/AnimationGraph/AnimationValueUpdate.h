#pragma once

#include <Base/Types.h>

namespace rocks {

class AnimationGraphInstance;
class CurveSet;

// 값 계산 한 차례의 인자다(AnimationValueEvaluator::BeginUpdate).
struct AnimationValueUpdate {
    // 이번 갱신의 번호다. 1 이상이고 부를 때마다 커진다.
    uint64 update = 1;
    // 마지막으로 성공한 갱신의 번호다. 0은 없음이다. 이보다 앞에 마지막으로 계산한 노드는 다시
    // 시작한 것으로 본다.
    uint64 lastUpdate = 0;
    // 흐른 시간(초)이다.
    double deltaSeconds = 0.0;
    // 마지막으로 평가한 결과의 커브다. 다음 BeginUpdate까지 있어야 한다. 없으면 nullptr이다.
    const CurveSet* poseCurves = nullptr;
    // 상태 값 노드가 읽는 인스턴스다. 없으면 nullptr이고, 상태 기계가 없는 것으로 본다.
    const AnimationGraphInstance* instance = nullptr;
};

} // namespace rocks
