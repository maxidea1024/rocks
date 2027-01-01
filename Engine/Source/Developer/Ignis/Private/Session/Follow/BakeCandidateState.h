#pragma once

#include <Base/Types.h>

namespace rocks::bake_session {

// 후보(고친 장면의 새 추출)의 상태다.
enum class BakeCandidateState : uint8 {
    None,
    Extracting,
    // 그만두게 했고 추출 스레드가 아직 끝나지 않았다.
    Stopping,
    Ready,
    // 고친 장면은 구울 수 없다. 까닭은 LightBakeSession::EditDiagnostics에 있다.
    Blocked,
};

} // namespace rocks::bake_session
