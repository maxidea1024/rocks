#include "BakeAttempt.h"

namespace rocks::bake_session {

BakeAttempt::~BakeAttempt() {
    cancelSource.Cancel();
    thread.Stop();
}

BakeAttemptState BakeAttempt::State() const noexcept {
    if (!hasStarted) {
        return BakeAttemptState::None;
    }

    const BakeThreadPhase phase = thread.Phase();
    if (isRetiring) {
        return phase == BakeThreadPhase::Done ? BakeAttemptState::None : BakeAttemptState::Retiring;
    }

    switch (phase) {
    case BakeThreadPhase::Baking:
        return BakeAttemptState::Computing;
    case BakeThreadPhase::Computed:
    case BakeThreadPhase::Building:
        return BakeAttemptState::Computed;
    case BakeThreadPhase::Done:
        break;
    }

    // 만들라고 하기 전에 끝났으므로 실패한 것이다.
    return BakeAttemptState::Failed;
}

void BakeAttempt::RequestStop() noexcept {
    cancelSource.Cancel();
    thread.RequestStop();
}

} // namespace rocks::bake_session
