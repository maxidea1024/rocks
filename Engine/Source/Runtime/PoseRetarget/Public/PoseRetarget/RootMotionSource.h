#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks {

// 대상의 루트를 무엇으로 움직이는지다(Docs/Design/PoseRetarget 4.4절 — UE ERootMotionSource).
ROCKS_ENUM()
enum class RootMotionSource : uint8 {
    // 원본의 루트가 움직인 것을 비율로 옮긴다.
    CopySourceRoot,
    // 대상의 골반 아래에 만든다. 원본의 루트가 움직이지 않는 클립에 쓴다.
    FollowTargetPelvis,
};

} // namespace rocks
