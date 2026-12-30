#pragma once

#include <Base/Types.h>

namespace rocks::render {

// 묶음 자리 하나를 갱신할 때의 표시다(비트 — Docs/Design/Renderer 55.2절). 둘 다 이전 변환을 지금
// 값으로 둔다(velocity 0). 표시가 없으면 이전 변환이 이어진다.
enum RenderInstanceSlotFlagBits : uint8 {
    // 새로 생겼거나 다른 인스턴스가 받은 자리다.
    RenderInstanceSlotReset = 1u << 0,
    // 이어지지 않는 이동이다(API의 teleport).
    RenderInstanceSlotTeleport = 1u << 1
};

} // namespace rocks::render
