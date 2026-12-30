#pragma once

#include <Core/Containers/Span.h>

namespace rocks {

// 마커 좌표를 구할 클립의 마커 시간이다(Docs/Design/AnimationRuntime 8.5절).
struct SyncMarkerTimes {
    // 시간 순서이고 [0, playLength] 안이다. 비어 있지 않다.
    Span<const double> seconds;
    // 0보다 크다.
    double playLength = 0.0;
    bool loop = true;
};

// 클립 시간을 마커 번호로 잰 값이다. 마커 1과 2의 한가운데면 1.5다. 마커 순서가 같은 두 클립의
// 좌표가 같은 만큼 가면 같은 마커를 지나 같은 지점에 닿는다.
//
// 반복이면 마지막 마커와 다음 바퀴의 첫 마커 사이가 한 구간이다. 첫 마커의 앞은 −1에서 0 사이이고,
// 클립의 끝은 처음보다 마커 수만큼 크다. 반복이 아니면 클립의 처음과 끝도 구간의 경계다. 처음이
// −1이고 끝이 마커 수다. 마커가 처음이나 끝에 놓여 있으면 그 마커의 번호다.
//
// 사용 예(따르는 클립을 이끄는 클립만큼 보내기):
//   const double moved = SyncMarkerCoordinate(leader, to) - SyncMarkerCoordinate(leader, from);
//   seconds = SyncMarkerSeconds(follower, SyncMarkerCoordinate(follower, seconds) + moved);
//
// 계약(ROCKS_ASSERT): times는 위의 규칙에 맞고 seconds는 [0, playLength] 안이다.
ROCKS_ANIMATIONRUNTIME_API double SyncMarkerCoordinate(const SyncMarkerTimes& times,
                                                       double seconds) noexcept;

// 마커 좌표의 클립 시간이다(SyncMarkerCoordinate의 반대). 반복이면 바퀴를 풀어 낸다. 지금 바퀴의
// 앞이면 음수이고 뒤면 playLength보다 크다. 반복이 아니면 [0, playLength]로 자른다.
// 계약(ROCKS_ASSERT): times는 위의 규칙에 맞고 coordinate는 유한하다.
ROCKS_ANIMATIONRUNTIME_API double SyncMarkerSeconds(const SyncMarkerTimes& times,
                                                    double coordinate) noexcept;

} // namespace rocks
