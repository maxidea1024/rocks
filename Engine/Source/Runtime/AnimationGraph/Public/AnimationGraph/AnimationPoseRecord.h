#pragma once

#include <AnimationGraph/AnimationPoseSync.h>
#include <AnimationGraph/AnimationRemainingTime.h>
#include <Base/Types.h>

namespace rocks {

// pose 노드 하나가 갱신과 평가 사이에 기억하는 것이다(Docs/Design/AnimationGraph 14.5절).
struct AnimationPoseRecord {
    // 마지막으로 갱신하라고 한 번호와 실제로 갱신한 번호다. 0은 없음이다.
    uint64 requested = 0;
    uint64 updated = 0;
    // 결과에서 차지하는 비율과 root motion의 비율이다.
    float weight = 0.0f;
    float rootMotion = 0.0f;
    // 저장한 pose의 결과를 읽는 노드의 수다. 평가할 때마다 다시 센다.
    uint32 readers = 0;
    // 마지막으로 이 노드를 지나 올라간 관성 요청의 번호다. 0은 없음이다.
    uint64 inertialRequest = 0;
    // 이 노드가 마지막으로 진행한 재생의 남은 시간이다. 표본이면 끝나지 않는 재생으로 본다.
    AnimationRemainingTime remaining;
    // 부르는 노드만 쓴다. remaining을 준 안쪽 재생의 가중이다. 0이면 셀 재생이 없었다.
    float remainingWeight = 0.0f;
    // 위쪽 Sync 노드에서 내려온 그룹이다.
    AnimationPoseSync sync;
    // 결과가 든 버퍼의 번호다.
    uint32 output = 0;
    bool inactive = false;
    bool evaluate = false;
    // 처음 상태로 되돌리라는 부탁이 있다. 갱신될 때까지 남는다.
    bool reset = false;
    // 읽는 노드가 결과의 버퍼를 가져갔다.
    bool taken = false;
};

} // namespace rocks
