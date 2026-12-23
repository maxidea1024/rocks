#pragma once

#include <Base/Types.h>

namespace rocks {

// 유효성 hook이 바뀔 때마다 오르는 번호다(처음 0 — hook 없음). 등록부가 hook이 바뀐 것을 안다.
// 포인터로 견주면 놓은 자리에 새 hook이 생긴 것을 놓친다. 게임 스레드 전용이다.
uint64 LightingValiditySerial() noexcept;

} // namespace rocks
