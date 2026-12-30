#pragma once

#include <Core/Text/Name.h>

namespace rocks {

// marker 공간 위치다(Docs/Design/AnimationRuntime 8.4절, UE FMarkerSyncAnimPosition). 지난 marker
// 이름(None이면 클립 시작 경계), 향하는 marker 이름(None이면 끝 경계), 두 marker 사이 비율([0, 1] —
// 0이면 앞 marker)이다. 동기 그룹의 leader가 만들고 follower가 자기 클립 시간으로 바꾼다.
struct MarkerSyncPosition {
    Name previousMarker;
    Name nextMarker;
    float positionBetweenMarkers = 0.0f;
};

} // namespace rocks
