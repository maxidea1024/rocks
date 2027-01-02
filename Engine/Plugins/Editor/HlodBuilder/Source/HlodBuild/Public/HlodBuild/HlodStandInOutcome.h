#pragma once

#include <Base/Types.h>

namespace rocks {

// 대신 하나를 어떻게 마쳤는지다(HlodStandInRun::Step).
enum class HlodStandInOutcome : uint8 {
    // 게시된 결과가 그대로 맞아 이어 쓴다.
    Reused,
    // 멈췄던 일의 결과 파일을 이어 쓴다.
    Resumed,
    // 새로 구웠다.
    Baked,
    // 굽지 못했다. 까닭은 HlodStandInFailure에 있다.
    Failed,
    // 소스인 앞 단계의 대신을 굽지 못해 시작하지 않았다.
    Blocked
};

} // namespace rocks
