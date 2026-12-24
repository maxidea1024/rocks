#pragma once

#include <Abilities/AbilityCueEvent.h>
#include <Abilities/AbilityCueParameters.h>
#include <Core/Math/Transform.h>
#include <Core/Optional.h>
#include <Object/ObjectHandle.h>
#include <Tags/TagId.h>

namespace rocks::detail {

// 받아 두고 LateUpdate에 낼 신호 하나다(Docs/Design/Abilities 8.6절).
struct QueuedAbilityCue {
    AbilityCueEvent event = AbilityCueEvent::Executed;
    tags::TagId tag{};
    ObjectHandle component{};
    ObjectHandle target{};
    AbilityCueParameters parameters{};
    // 받은 때다(World의 게임 시각, 초).
    double time = 0.0;
    // 신호에 위치가 없을 때, 받은 때 대상이 있던 자리다. 내기 전에 대상이 사라지면 여기에 낸다.
    Optional<Transform> targetPlace{};
    // 처음 볼 때 한 번만 할 일(앞선 loop 끄기, 몸 Actor에 묻기)을 했는지다.
    bool begun = false;
    // 에셋을 읽지 못해 다음 프레임으로 넘어온 적이 있는지다.
    bool waited = false;
    // 끄기만 한다. 다시 만들어진 컴포넌트가 보낸 Removed다.
    bool stopsOnly = false;
    // 기다리는 동안 그것을 끄는 Removed가 지나갔다. 연출 Actor에 건네지 않는다. 끝낼 신호가 다시
    // 오지 않는다.
    bool ended = false;
    // 끝났다. 줄을 정리할 때 뺀다.
    bool done = false;
};

} // namespace rocks::detail
