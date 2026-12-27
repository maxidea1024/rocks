#pragma once

#include <Base/Types.h>
#include <Core/Math/RandomStream.h>

namespace rocks {

// 클립의 이벤트를 모으는 조건이다(ClipEventFilterContext — Docs/Design/AnimationRuntime 8.2절).
struct AnimationGraphEventStep {
    // 확률이 있는 이벤트가 쓴다.
    RandomStream& random;
    bool dedicatedServer = false;
    // 메시가 이번 프레임에 쓸 것으로 보는 LOD다. 메시가 없으면 −1이다.
    int32 predictedLod = -1;
};

} // namespace rocks
