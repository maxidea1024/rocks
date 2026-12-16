#pragma once

#include <Base/Types.h>

namespace rocks {

// 커서를 게임 창 안에 가두는 규칙이다(UE EMouseLockMode — EngineBaseTypes.h 56–66행,
// Docs/Design/UiToolkit 51.5절).
enum class MouseLockMode : uint8 {
    DoNotLock,
    // capture하는 동안 가둔다(UE 엔진 기본).
    LockOnCapture,
    LockAlways,
    // 전체 화면일 때만 가둔다.
    LockInFullscreen
};

} // namespace rocks
