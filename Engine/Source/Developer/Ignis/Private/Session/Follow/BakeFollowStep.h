#pragma once

#include "BakeFollowInput.h"

namespace rocks::bake_session {

// 굽는 동안 고친 것을 따라가는 세션이 다음에 할 일이다.
enum class BakeFollowStep : uint8 {
    // 다음 프레임에 다시 본다.
    Wait,
    // 장면을 뒤 스레드에서 다시 읽는다.
    Extract,
    StopExtract,
    DropCandidate,
    // 장면이 같다. 도는 worker를 두고 장면 밖의 값만 후보의 것으로 바꾼다.
    Adopt,
    // 도는 worker를 취소한다.
    Retire,
    // 후보의 장면으로 worker를 띄운다.
    Launch,
    // 이제 고쳐도 따라가지 않는다. 계산을 마친 시도의 atlas를 만들어 저장한다.
    AllowBuild,
    // worker가 실패한 시도로 끝낸다.
    EndWithAttempt,
    // 구울 수 없는 장면으로 끝낸다.
    EndBlocked,
    // World가 없어져 읽을 장면이 없다.
    EndWithoutWorld,
};

// 상태에서 다음에 할 일을 정한다(Docs/Design/Ignis 14.20.9절 IG-V6b의 표). 순서는 여기서만 나온다.
// Wait가 나올 때까지 하고 다시 부른다. 추출 스레드, 물러나는 시도, 도는 worker는 저마다 하나를 넘지
// 않는다.
ROCKS_IGNIS_API BakeFollowStep NextFollowStep(const BakeFollowInput& input) noexcept;

} // namespace rocks::bake_session
