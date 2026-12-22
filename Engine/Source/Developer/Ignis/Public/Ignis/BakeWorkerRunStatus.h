#pragma once

#include <Base/Types.h>

namespace rocks {

// 굽기 worker를 돌린 결과다.
enum class BakeWorkerRunStatus : uint8 {
    // 결과가 온전하다. 게시할 수 있다.
    Ok,
    // 취소했다. 끝난 단위는 남아 이어 쓸 수 있다.
    Cancelled,
    // 실패했다. 진단에 Error가 하나 이상 있다.
    Failed,
};

} // namespace rocks
