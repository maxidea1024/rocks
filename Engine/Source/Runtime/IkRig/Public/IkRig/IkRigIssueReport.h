#pragma once

#include <Base/Types.h>

namespace rocks {

// rig의 실행 사본을 만들 때 찾은 잘못을 알리는 방법이다.
enum class IkRigIssueReport : uint8 {
    // 잘못마다 경고 로그 하나다.
    Log,
    // 알리지 않는다. 값을 끄는 동안 사본을 거듭 만드는 편집기가 쓴다. 잘못은 ValidateIkRig로 따로
    // 보인다.
    None,
};

} // namespace rocks
