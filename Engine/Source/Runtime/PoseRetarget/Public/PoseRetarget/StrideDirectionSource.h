#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks {

// 보폭 step이 지금의 앞 방향을 구하는 곳이다(Docs/Design/PoseRetarget 4.2절 — UE
// EWarpingDirectionSource).
ROCKS_ENUM()
enum class StrideDirectionSource : uint8 {
    // step이 고치는 목표들이 함께 돈 각이다. 서서 걷는 캐릭터에 맞고, 손의 목표도 있어야 한다.
    Goals,
    // 사슬이 돈 각이다. 척추가 누운 네발짐승에 맞는다.
    Chain,
    // 뼈대의 첫 본이 돈 각이다. 앞의 step이 루트 본을 돌려 두어야 한다.
    RootBone,
};

} // namespace rocks
