#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks {

// 조립 rig에서 노드가 다루는 모듈이다(Docs/Design/ControlRig 18.9절). 저장하는 값이라 번호를 바꾸지
// 않는다.
ROCKS_ENUM()
enum class RigModuleLevel : uint8 {
    This = 0,
    // 뿌리 모듈이면 없다.
    Parent = 1,
    // 자기 위의 가장 위 모듈이다. 뿌리 모듈이면 자기다.
    Root = 2
};

inline constexpr uint32 RigModuleLevelCount = 3;

} // namespace rocks
