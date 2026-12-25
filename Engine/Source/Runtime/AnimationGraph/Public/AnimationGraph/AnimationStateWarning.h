#pragma once

#include <Base/Types.h>
#include <Core/Text/Name.h>

namespace rocks {

enum class AnimationStateWarningKind : uint8 {
    // 입구가 분기점인데 갈 수 있는 전이가 없어 참조 pose를 냈다.
    EntryBlocked,
    // 진행 중인 전이가 AnimationMaxActiveTransitions를 넘어 가장 오래된 것을 끝냈다.
    TooManyTransitions,
    // 전이 요청이 maxRequests를 넘어 가장 오래된 것을 버렸다.
    TooManyRequests
};

// 상태 기계가 실행하다가 알리는 것이다. 상태 기계마다 종류 하나에 한 번만 나온다.
struct AnimationStateWarning {
    AnimationStateWarningKind kind = AnimationStateWarningKind::EntryBlocked;
    Name machine;
};

} // namespace rocks
