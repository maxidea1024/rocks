#pragma once

#include <Base/Types.h>

namespace rocks::render {

// 편집 picking이 맞힌 인스턴스 묶음의 자리다(Docs/Design/Renderer 55.5절 RSI3a). 묶음이 아닌
// 인스턴스는 generation이 0이다.
//
// 사용 예(결과의 칸 하나):
//   const EditorPickInstanceSlot slot = result.instanceSlots[cell];
//   if (!slot.IsNull()) {
//       ... // 묶음 result.instances[cell]의 slot.slot 자리다
//   }
struct EditorPickInstanceSlot {
    uint32 slot = 0;
    // 자리를 새로 받을 때마다 커지는 세대다. 판정 뒤에 자리가 바뀌었는지 이 값으로 안다.
    uint32 generation = 0;

    bool IsNull() const noexcept {
        return generation == 0;
    }

    friend bool operator==(EditorPickInstanceSlot, EditorPickInstanceSlot) = default;
};

} // namespace rocks::render
