#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks {

// ControlRigLink가 값을 옮기는 방향이다. 저장하는 값이라 번호를 바꾸지 않는다.
ROCKS_ENUM(ScriptType)
enum class ControlRigLinkDirection : uint8 {
    // 컴포넌트의 자리를 rig의 요소에 쓴다. rig를 풀기 전이다.
    Input = 0,
    // rig의 요소의 자리를 컴포넌트에 쓴다. rig를 푼 뒤다.
    Output = 1
};

} // namespace rocks
