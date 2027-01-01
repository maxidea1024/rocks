#pragma once

#include <Base/Types.h>

namespace rocks {

// 굽는 동안 고친 것을 따라가는 상태다(Docs/Design/Ignis 14.20.9절).
enum class LightBakeEditState : uint8 {
    // 고쳐도 따라가지 않는다. 결과는 도는 굽기를 시작한 때의 장면이다.
    Off,
    // 도는 굽기가 지금 장면이다.
    Current,
    // 고친 것이 있다. 조용해지거나 끌기가 끝나기를 기다린다.
    Waiting,
    // 고친 장면을 읽거나, 새로 굽기 전에 앞의 worker가 끝나기를 기다린다.
    Updating,
    // 고친 장면은 구울 수 없다. 앞의 장면을 계속 굽지만 저장하지 않는다. 까닭은
    // LightBakeSession::EditDiagnostics에 있다. 다시 고치면 풀린다.
    Blocked,
};

} // namespace rocks
