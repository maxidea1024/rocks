#pragma once

#include <Base/Types.h>

namespace rocks::bake_session {

// 도는 시도(BakeAttempt)의 상태다.
enum class BakeAttemptState : uint8 {
    // 없거나, 물러나던 것이 끝났다.
    None,
    // worker가 계산한다.
    Computing,
    // 계산이 끝났고 atlas를 만들라는 말을 기다린다.
    Computed,
    // worker가 실패했다.
    Failed,
    // 새 장면 때문에 취소했고 worker가 아직 끝나지 않았다.
    Retiring,
};

} // namespace rocks::bake_session
