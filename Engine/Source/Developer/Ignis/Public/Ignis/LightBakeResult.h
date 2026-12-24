#pragma once

#include <Base/Types.h>

namespace rocks {

// 굽기가 어떻게 끝났는지다(Docs/Design/Ignis 14.16.4절).
enum class LightBakeResult : uint8 {
    Succeeded,
    // 지금 자료가 최신이라 굽지 않았다(LightBakeRequest::skipIfCurrent).
    UpToDate,
    // 취소했다. 이미 확정한 Level의 결과는 남는다.
    Cancelled,
    // 진단의 Error 때문에 굽기를 시작하지 못했다.
    Blocked,
    // 계산하거나 결과를 읽지 못했다.
    ComputeFailed,
    // 라이트맵이나 Level을 저장하지 못했다. LightBakeOutcome::levels가 어느 것인지 알려 준다.
    PublishFailed,
};

} // namespace rocks
