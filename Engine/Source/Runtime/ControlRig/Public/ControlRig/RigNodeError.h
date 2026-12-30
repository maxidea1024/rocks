#pragma once

#include <Base/Types.h>

namespace rocks {

// 노드가 일을 하지 못한 까닭이다(Docs/Design/ControlRig 4.6절). 게임은 멈추지 않고, 같은 노드의
// 같은 오류는 한 번만 알린다.
enum class RigNodeError : uint8 {
    // 이름의 요소가 계층에 없다. 예: 메시에 없는 본.
    MissingElement,
    // 요소가 있지만 노드가 다루는 종류가 아니다. 예: 본에 컨트롤 값을 쓴다.
    WrongElementKind,
    // 유한하지 않은 값이나 길이가 0인 회전을 요소에 쓰려 했다.
    NotFinite,
    // 배열의 범위 밖이다.
    IndexOutOfRange,
    // 이 이벤트에서는 할 수 없다. 예: Forward에서 요소를 더한다.
    NotAllowed,
    // 부모가 서로를 따르게 된다.
    ParentCycle,
    // 배열의 길이나 반복 안의 상태가 한도를 넘었다.
    LimitExceeded,
    OutOfMemory,
    // 그 밖에 값이 뜻이 없다.
    InvalidValue
};

inline constexpr uint32 RigNodeErrorCount = 9;

// 로그와 편집기에 보일 영어의 글이다. 정적 글자다.
ROCKS_CONTROLRIG_API const char* DescribeRigNodeError(RigNodeError error) noexcept;

} // namespace rocks
