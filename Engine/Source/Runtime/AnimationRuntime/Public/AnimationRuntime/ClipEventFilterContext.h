#pragma once

#include <Base/Types.h>

namespace rocks {

// 이벤트를 queue에 넣을지 가르는 인스턴스 상태다(Docs/Design/AnimationRuntime 8.2절, UE
// FAnimNotifyQueue::AddAnimNotifiesToDest의 인자·PredictedLODLevel).
// - sourceIsLeader: 동기 그룹의 leader 재생인지다(아니면 triggerOnFollower 이벤트만 낸다).
// - dedicatedServer: 전용 서버에서 도는지다(참이면 triggerOnDedicatedServer 이벤트만 낸다).
// - instanceWeight: 그 재생의 blend weight다(triggerWeightThreshold ≤ weight인 이벤트만 낸다).
// - predictedLod: 예측 mesh LOD다. 기본 −1은 컴포넌트 없음(UE FAnimNotifyQueue::Reset 값)이다.
// - inactive: 섞기에서 밀려난 가지의 재생인지다(UE bIsActiveContext의 반대). 거르지 않고
//   QueuedClipEvent::fromInactive에 적기만 한다.
struct ClipEventFilterContext {
    bool sourceIsLeader = true;
    bool dedicatedServer = false;
    float instanceWeight = 1.0f;
    int32 predictedLod = -1;
    bool inactive = false;
};

} // namespace rocks
