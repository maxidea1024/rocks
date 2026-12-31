#pragma once

#include <Base/Types.h>

namespace rocks {

// 굽기 세션의 상태다(Docs/Design/Ignis 14.16.4절).
enum class LightBakeState : uint8 {
    // 시작한 적이 없다.
    Idle,
    // 처음 장면을 읽는다. 고친 것을 따라가지 않는 굽기는 LightBakeSession::Start 안에서만 이
    // 상태다.
    Extracting,
    // worker가 계산한다. 굽는 동안 고친 장면을 다시 읽는 때도 이 상태다.
    Baking,
    // atlas를 만들어 저장한다.
    Assembling,
    // Level마다 결과를 확정하고 World에 적용한다.
    Publishing,
    // 끝났다. LightBakeSession::Outcome을 본다.
    Finished,
};

} // namespace rocks
