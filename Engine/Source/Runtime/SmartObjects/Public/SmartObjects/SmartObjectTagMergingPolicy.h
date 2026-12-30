#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks {

// 활동 태그가 객체와 자리에 모두 있을 때의 규칙이다(UE ESmartObjectTagMergingPolicy —
// Docs/Design/SmartObject 3.4절).
ROCKS_ENUM()
enum class SmartObjectTagMergingPolicy : uint8 {
    // 둘을 합친다.
    Combine,
    // 자리에 태그가 있으면 그것만, 없으면 객체의 태그다.
    Override
};

} // namespace rocks
