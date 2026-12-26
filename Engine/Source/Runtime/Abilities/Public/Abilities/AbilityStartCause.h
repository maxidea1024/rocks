#pragma once

#include <Base/Types.h>

namespace rocks {

// 능력을 시작시킨 것이다(Docs/Design/Abilities 6.6절). 플레이어나 코드가 시키지 않은 시작의 실패를
// 화면에 띄우지 않으려는 쪽이 본다.
enum class AbilityStartCause : uint8 {
    // 코드가 TryActivate와 같은 함수를 불렀다.
    Code,
    // 받아서 스스로 시작했다(AbilityDefinition::passive).
    Passive,
    // triggers의 이벤트다.
    Event,
    // triggers의 태그다.
    TagAdded,
    TagPresent,
    // 능력의 inputTag를 눌렀거나 누르고 있다(6.7절).
    Input,
};

} // namespace rocks
