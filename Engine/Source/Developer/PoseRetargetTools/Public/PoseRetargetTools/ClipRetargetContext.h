#pragma once

#include <Core/CancelToken.h>

namespace rocks {

class AssetDatabaseLock;
class AssetService;
class WorkerScheduler;

// RunClipRetarget이 쓸 것이다. 가리키는 것은 부르는 동안 살아 있어야 한다.
struct ClipRetargetContext {
    AssetService* service = nullptr;
    // service의 프로젝트의 잡은 쓰기 잠금이다.
    const AssetDatabaseLock* lock = nullptr;
    // 계산을 나눌 곳이다. 시작하지 않은 scheduler면 부른 스레드가 모두 계산한다.
    WorkerScheduler* scheduler = nullptr;
    // 취소하면 이번에 새로 만든 에셋을 지우고 Cancelled로 끝난다. ProgressScope를 띄운 창의 취소
    // 단추도 듣게 하려면 그 토큰을 준다(ProgressTaskHandle::Token).
    CancelToken cancel{};
};

} // namespace rocks
