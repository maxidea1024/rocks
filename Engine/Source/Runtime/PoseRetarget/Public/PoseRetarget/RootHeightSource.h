#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks {

// 대상의 루트의 높이를 어디서 얻는지다(Docs/Design/PoseRetarget 4.4절 — UE
// ERootMotionHeightSource).
ROCKS_ENUM()
enum class RootHeightSource : uint8 {
    // 원본의 루트가 오르내린 만큼을 비율로 옮긴다.
    CopySource,
    // 바닥(0)이다. 그 뒤에 globalRotationOffset과 globalOffset을 준다.
    Ground,
};

} // namespace rocks
