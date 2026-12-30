#pragma once

#include <Core/Error.h>
#include <Ignis/BakeWorkerRunStatus.h>

namespace rocks::bake_session {

// 세션 스레드가 끝난 까닭이다.
struct BakeThreadOutcome {
    BakeWorkerRunStatus status = BakeWorkerRunStatus::Failed;
    // 진단으로 나타낼 수 없는 실패다. 진단이 까닭을 말하면 None이다.
    ErrorCode error = ErrorCode::None;
};

} // namespace rocks::bake_session
