#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks {

// 자리 태그 조건이 보는 태그다(UE EGameplayInteractionMatchSlotTagSource — Docs/Design/SmartObject
// 6.5절).
ROCKS_ENUM()
enum class InteractionSlotTagSource : uint8 {
    // 정의의 자리에 적힌 활동 태그다. 객체의 활동 태그와 합치지 않는다.
    ActivityTags,
    // 게임이 바꾸는 실행 태그다.
    RuntimeTags
};

} // namespace rocks
