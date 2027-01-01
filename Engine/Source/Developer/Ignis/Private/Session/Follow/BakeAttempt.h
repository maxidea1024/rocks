#pragma once

#include "../../Preview/BakePreviewFeed.h"
#include "../BakeRevisionFolder.h"
#include "../BakeSessionThread.h"
#include "BakeAttemptState.h"

#include <Core/CancelToken.h>
#include <Core/Hash/ContentHash.h>
#include <Core/Memory/UniquePtr.h>
#include <Ignis/BakeExtractResult.h>

namespace rocks::bake_session {

// 장면 하나를 굽는 시도다(Docs/Design/Ignis 14.20.9절 IG-V6b): 추출 결과, 폴더, worker를 기다리는
// 스레드, 미리보기 받기를 묶는다. 굽는 동안 장면을 고치면 새 시도가 이것을 대신한다. 부수면
// 스레드가 끝나기를 기다린다.
//
// worker를 띄우지 않은 시도도 있다. 굽지 못하거나 구울 필요가 없는 장면의 추출 결과만 쥔다.
struct BakeAttempt {
    BakeAttempt() noexcept = default;
    ~BakeAttempt();
    BakeAttempt(const BakeAttempt&) = delete;
    BakeAttempt& operator=(const BakeAttempt&) = delete;

    BakeAttemptState State() const noexcept;

    // worker와 스레드를 멈추게 한다. 기다리지 않는다.
    void RequestStop() noexcept;

    // 스레드가 끝났거나 띄운 적이 없다.
    bool IsDone() const noexcept {
        return !hasStarted || thread.Phase() == BakeThreadPhase::Done;
    }

    UniquePtr<BakeExtractResult> extracted;
    ContentHash revision;
    BakeRevisionFolder folder;
    // 이 시도의 worker만 취소한다. 세션의 취소에 이어진다.
    CancelSource cancelSource;
    // 스레드가 쓰므로 스레드보다 먼저 둔다.
    bake_preview::BakePreviewFeed preview;
    BakeSessionThread thread;
    bool hasStarted = false;
    // 새 장면 때문에 취소했다.
    bool isRetiring = false;
};

} // namespace rocks::bake_session
