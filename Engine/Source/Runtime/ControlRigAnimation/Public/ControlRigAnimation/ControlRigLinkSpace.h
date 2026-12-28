#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks {

// ControlRigLink가 요소와 컴포넌트의 자리를 맞추는 기준이다. 저장하는 값이라 번호를 바꾸지 않는다.
ROCKS_ENUM(ScriptType)
enum class ControlRigLinkSpace : uint8 {
    // 둘이 World의 같은 곳에 있다.
    World = 0,
    // 값을 그대로 옮긴다. 요소의 rig 기준 자리와, 인스턴스면 메시 기준의 자리, 그 밖의 컴포넌트면
    // 붙어 있는 곳 기준의 자리가 같다. 떨어져 있는 둘이 같은 모양으로 움직이게 할 때 쓴다.
    Component = 1
};

} // namespace rocks
