#pragma once

#include <Base/Types.h>

namespace rocks {

// rig를 실행하는 때다(Docs/Design/ControlRig 4.2절). 번호는 저장하는 값이라 바꾸지 않는다.
enum class RigEvent : uint8 {
    // 메시에 맞춰 요소를 더하거나 뺀다. 이것과 PostConstruction만 계층의 구조를 바꿀 수 있다.
    Construction = 0,
    // 매 프레임 컨트롤에서 자세를 만든다.
    Forward = 1,
    // 자세에서 컨트롤의 값을 되구한다.
    Backward = 2,
    // 편집기에서 컨트롤을 끄는 동안 Forward보다 먼저 돈다.
    Interaction = 3,
    // 게임이나 다른 이벤트가 이름으로 부른다.
    Named = 4,
    // Construction에 이어 돈다. 조립 rig에서는 모든 모듈이 만들기를 마친 뒤다. 아래의 셋은 밖에서
    // 따로 부르지 못한다. Construction이나 Forward를 부르면 함께 돈다(18.7절).
    PostConstruction = 5,
    // Forward의 앞이다. 조립 rig에서는 모든 모듈의 Forward보다 앞선다.
    PreForward = 6,
    // Forward의 뒤다. 조립 rig에서는 모든 모듈의 Forward보다 뒤다.
    PostForward = 7,
    // 편집기가 모듈의 커넥터를 이을 곳을 고를 때 돈다. 게임에서는 돌지 않는다(18.8절).
    Connect = 8
};

inline constexpr uint32 RigEventCount = 9;

// 계층의 구조를 바꿀 수 있는 이벤트인지다.
constexpr bool IsConstructionEvent(RigEvent event) noexcept {
    return event == RigEvent::Construction || event == RigEvent::PostConstruction;
}

} // namespace rocks
