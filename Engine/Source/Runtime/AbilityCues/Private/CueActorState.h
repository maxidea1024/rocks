#pragma once

namespace rocks::detail {

// 연출 Actor가 켜졌고 보이고 부딪치는지다. 클래스가 OnAwake까지 정한 것을 적어 두고 쓸 때마다
// 되돌린다(Docs/Design/Abilities 8.7절).
struct CueActorState {
    bool enabled = true;
    bool hidden = false;
    bool collides = true;
};

} // namespace rocks::detail
