#pragma once

#include <Core/Error.h>
#include <Ignis/LightBakeEditState.h>

namespace rocks {

// 굽는 동안 고친 것을 따라가는 상태다(LightBakeSession::EditStatus).
struct LightBakeEditStatus {
    friend constexpr bool operator==(const LightBakeEditStatus&,
                                     const LightBakeEditStatus&) noexcept = default;

    LightBakeEditState state = LightBakeEditState::Off;
    // Blocked인 까닭 가운데 진단으로 나타낼 수 없는 것이다: 디스크가 가득 참, 메모리 부족 등. 이런
    // 실패는 고치지 않아도 조금 뒤에 다시 해 본다. 없으면 None이다.
    ErrorCode error = ErrorCode::None;
    // 고친 장면으로 worker를 다시 띄운 수다. 바뀌면 LightBakeSession::PreviewObjects도 바뀌었다.
    uint32 restarts = 0;
    // 고친 장면을 구울 수 없었던 수다. 바뀌면 LightBakeSession::EditDiagnostics도 새로 적었다.
    uint32 blocks = 0;
};

} // namespace rocks
