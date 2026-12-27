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
    CancelToken cancel{};
};

} // namespace rocks
