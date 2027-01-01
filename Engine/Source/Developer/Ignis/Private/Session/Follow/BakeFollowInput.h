#pragma once

#include "BakeAttemptState.h"
#include "BakeCandidateState.h"
#include "BakeEditState.h"

namespace rocks::bake_session {

// 굽는 동안 고친 것을 따라갈 때 다음에 할 일을 정하는 상태다(NextFollowStep).
struct BakeFollowInput {
    BakeAttemptState attempt = BakeAttemptState::None;
    BakeCandidateState candidate = BakeCandidateState::None;
    BakeEditState edits = BakeEditState::None;
    // 거짓이면 도는 시도로 끝낸다.
    bool isFollowing = false;
    // 굽던 World가 아직 있다. 거짓이면 isFollowing도 거짓이다.
    bool hasWorld = true;
    // 준비된 후보의 장면이 도는 시도의 것과 같다.
    bool isSameScene = false;
    // 계산이 끝난 뒤 새로 시작한 에셋 견주기 한 바퀴에서 바뀐 것이 없다.
    bool areAssetsCurrent = false;
};

} // namespace rocks::bake_session
