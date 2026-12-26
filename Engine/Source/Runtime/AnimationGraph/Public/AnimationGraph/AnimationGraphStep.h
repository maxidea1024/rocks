#pragma once

#include <AnimationGraph/AnimationGraphEventStep.h>
#include <Base/Types.h>

namespace rocks {

class AnimationCompositionPlayer;

// 그래프 갱신 하나의 인자다(AnimationGraphInstance::Update — Docs/Design/AnimationGraph 14.4절).
struct AnimationGraphStep {
    // 재생이 갈 시간(초)이다. 0 이상이고 유한하다.
    double deltaSeconds = 0.0;
    // 지금의 월드 시간(초)이다. 상태 기계의 minTimeBeforeReentry가 쓴다. 유한하다.
    double worldSeconds = 0.0;
    // 이번 갱신이 다루는 월드 시간(초)이다. deltaSeconds와 달리 재생 배율을 곱하지 않는다. 이 동안
    // 한순간이라도 살아 있던 전이 요청을 본다. 0 이상이고 유한하다.
    double worldDeltaSeconds = 0.0;
    // 지금의 LOD 번호다. maxLod를 넘은 노드는 입력을 그대로 넘긴다(17.8절).
    int32 lod = 0;
    // 슬롯 노드가 읽을 컴포지션이다. 블렌드 아웃하는 컴포지션은 동기 그룹도 이끈다(18.9절). 갱신이
    // 끝나면 가리키지 않는다. nullptr이면 도는 재생이 없는 것으로 본다. 슬롯 노드가 관성 요청도
    // 읽으므로, 갱신이 성공하면 부르는 쪽이 요청을 비운다.
    const AnimationCompositionPlayer* compositions = nullptr;
    // 그래프의 재생에서 root motion을 뽑는다. 참이면 lockRoot도 참이어야 한다(ROCKS_ASSERT).
    bool extractRootMotion = false;
    // 평가할 때 root motion을 켠 클립의 root를 고정한다. lockSlotRoot는 슬롯의 재생에만 쓴다.
    bool lockRoot = false;
    bool lockSlotRoot = false;
    // nullptr이면 이벤트를 모으지 않는다.
    const AnimationGraphEventStep* events = nullptr;
};

} // namespace rocks
