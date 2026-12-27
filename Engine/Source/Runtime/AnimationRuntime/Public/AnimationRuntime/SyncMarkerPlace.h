#pragma once

#include <AnimationRuntime/SyncMarkerCoordinate.h>
#include <Base/Types.h>

namespace rocks {

// 마커 좌표에 놓인 클립의 자리다(Docs/Design/AnimationRuntime 8.5절).
struct SyncMarkerPlace {
    // 클립 시간(초)이다. 0에서 클립 길이까지다.
    double seconds = 0.0;
    // 좌표가 클립을 돈 횟수다. 세지 못할 만큼 많을 수 있어 실수다. 반복이 아니면 0이다.
    double laps = 0.0;
    // 바퀴를 뺀 좌표다. 반복이 아니면 클립의 처음과 끝을 넘은 값도 그대로 둔다.
    double coordinate = 0.0;
};

// 좌표에 놓인 자리다. 좌표가 마커의 번호면 시간도 그 마커의 시간과 정확히 같다. 계약(ROCKS_ASSERT):
// SyncMarkerSeconds와 같다.
ROCKS_ANIMATIONRUNTIME_API SyncMarkerPlace PlaceSyncMarker(const SyncMarkerTimes& times,
                                                           double coordinate) noexcept;

// 좌표 phase와 같은 지점(phase에서 period의 배수만큼 떨어진 좌표) 가운데 near초에 가장 가까운
// 자리다. 반복이면 클립의 끝과 처음을 이어 잰다. 거리가 같으면 앞의 것이다.
//
// 사용 예(이끄는 클립과 같은 지점으로 옮기기. 마커의 순서가 같아 period는 순서의 길이다):
//   const SyncMarkerPlace place =
//       FindNearestSyncMarker(follower, 2, SyncMarkerCoordinate(leader, leaderSeconds), seconds);
//
// 계약(ROCKS_ASSERT): times는 SyncMarkerCoordinate의 규칙에 맞는다. period는 1 이상이고 마커 수의
// 약수다. phase는 유한하다. near는 [0, playLength] 안이다.
ROCKS_ANIMATIONRUNTIME_API SyncMarkerPlace FindNearestSyncMarker(const SyncMarkerTimes& times,
                                                                 uint32 period, double phase,
                                                                 double near) noexcept;

} // namespace rocks
