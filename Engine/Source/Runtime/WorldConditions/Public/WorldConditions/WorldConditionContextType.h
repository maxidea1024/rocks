#pragma once

#include <Base/Types.h>

namespace rocks {

// 문맥 data 값이 언제까지 같은지다(UE EWorldConditionContextDataType).
enum class WorldConditionContextType : uint8 {
    // 평가할 때마다 다를 수 있다. 이 값을 읽은 답은 캐시하지 않는다. 활성화 때는 없을 수 있다.
    Dynamic,
    // 활성화부터 비활성화까지 같은 값이다. 활성화 때도 있어야 한다.
    Persistent
};

} // namespace rocks
