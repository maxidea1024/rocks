#pragma once

#include <Base/Types.h>

namespace rocks::ignis {

// IgnisWorker의 종료 코드다(Docs/Design/Ignis 14.10.12절).
enum class BakeWorkerExit : uint8 {
    // result.rigr까지 썼다.
    Success = 0,
    // 명령줄이나 장면 파일이 잘못됐다.
    BadInput = 1,
    // 계산이나 파일 쓰기에 실패했다.
    Failed = 2,
    // --print-version: 고른 denoiser를 이 컴퓨터에서 쓸 수 없다.
    Unsupported = 3,
    // 취소했다(ProgressCancelledExitCode와 같다). 끝난 단위 파일은 남아 이어 쓸 수 있다.
    Cancelled = 130,
};

} // namespace rocks::ignis
