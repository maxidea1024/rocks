#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks {

// 같은 이름의 요청이 남아 있을 때 하는 일이다(Docs/Design/AnimationGraph 6.6절, UE
// ETransitionRequestOverwriteMode). 번호는 저장 값이라 바꾸지 않는다.
ROCKS_ENUM()
enum class AnimationTransitionOverwrite : uint8 {
    // 하나 더 더한다.
    Append = 0,
    // 새 요청을 버린다. 실패가 아니다.
    Ignore = 1,
    // 가장 새것을 새 요청으로 바꾼다. 이미 쓴 기록도 지운다.
    Overwrite = 2
};

} // namespace rocks
