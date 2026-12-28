#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks {

// Modify Transforms가 값을 쓰는 법이다(UE EControlRigModifyBoneMode, Docs/Design/ControlRig
// 14.1절). 저장하는 값이라 번호를 바꾸지 않는다.
ROCKS_ENUM()
enum class RigModifyMode : uint8 {
    // 부모를 기준으로 한 변환을 값으로 바꾼다.
    OverrideLocal = 0,
    // rig의 공간의 변환을 값으로 바꾼다.
    OverrideGlobal = 1,
    // 요소를 기준으로 값만큼 더 움직인다.
    AdditiveLocal = 2,
    // rig의 원점을 기준으로 값만큼 더 움직인다.
    AdditiveGlobal = 3
};

} // namespace rocks
