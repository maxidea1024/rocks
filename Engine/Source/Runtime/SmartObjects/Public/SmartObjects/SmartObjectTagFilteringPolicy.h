#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks {

// 사용자 태그 질의가 객체와 자리에 모두 있을 때의 규칙이다(UE ESmartObjectTagFilteringPolicy —
// Docs/Design/SmartObject 3.4절). 빈 질의는 맞는 것으로 본다.
ROCKS_ENUM()
enum class SmartObjectTagFilteringPolicy : uint8 {
    // 사용자 태그를 보지 않는다.
    NoFilter,
    // 객체와 자리의 질의가 모두 맞아야 한다.
    Combine,
    // 자리에 질의가 있으면 그것만, 없으면 객체의 질의를 본다.
    Override
};

} // namespace rocks
