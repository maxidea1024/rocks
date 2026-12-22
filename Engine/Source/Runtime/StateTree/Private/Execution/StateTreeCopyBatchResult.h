#pragma once

#include <Base/Types.h>

namespace rocks {

// 복사 묶음 하나의 결과다(Docs/Design/StateTree 7.9·8.6절).
enum class StateTreeCopyBatchResult : uint8 {
    // 모두 복사했다.
    Copied,
    // 소스 자리나 주소를 얻지 못해 빠진 복사가 있다. 나머지는 복사했다.
    Skipped,
    // 할당이 실패해 멈췄다(Error·requestedStop 뒤).
    Failed
};

} // namespace rocks
