#pragma once

#include <Base/Types.h>
#include <Core/Math/Vector3.h>
#include <Navigation/NavGeometry.h>

namespace rocks::navigation {

// 디버그 표시가 view 둘레에서 모아 둔 입력 형상이다(Docs/Design/Navigation 9.6절 ND80). 색인의 판과
// 그리는 거리가 그대로이고 view가 여유 안에 있으면 다시 쓴다.
struct NavDebugCollection {
    NavGeometry geometry;
    // 모은 자리와 그때의 면 거리(0이면 모두)다.
    Vec3d center;
    double fillDistance = 0.0;
    uint64 indexRevision = 0;
    // 저장한 표면의 바닥을 모았으면 그 agent와 navmesh다(14.6절).
    usize surfaceAgent = 0;
    uint64 surfaceSerial = 0;
    uint64 surfaceVersion = 0;
    bool valid = false;
};

} // namespace rocks::navigation
