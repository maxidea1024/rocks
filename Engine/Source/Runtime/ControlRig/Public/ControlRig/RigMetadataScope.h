#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks {

// 조립 rig에서 누가 단 메타데이터와 태그인지다(Docs/Design/ControlRig 18.9절). 보통 rig에서는 모두
// 같다. 저장하는 값이라 번호를 바꾸지 않는다.
ROCKS_ENUM()
enum class RigMetadataScope : uint8 {
    // 이 모듈이 단 것이다.
    Module = 0,
    // 부모 모듈이 단 것이다. 뿌리 모듈이면 자기다.
    Parent = 1,
    // 자기 위의 가장 위 모듈이 단 것이다. 뿌리 모듈이면 자기다.
    Root = 2,
    // Module 핀에 적은 모듈이 단 것이다.
    Named = 3,
    // 모듈에 딸리지 않은 것이다. 바탕의 요소에 에셋으로 적은 것이다.
    Rig = 4
};

inline constexpr uint32 RigMetadataScopeCount = 5;

} // namespace rocks
