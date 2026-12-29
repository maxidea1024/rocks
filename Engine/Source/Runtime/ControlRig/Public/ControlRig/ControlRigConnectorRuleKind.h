#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks {

// 커넥터의 후보를 거르는 규칙의 종류다(Docs/Design/ControlRig 18.8절).
ROCKS_ENUM()
enum class ControlRigConnectorRuleKind : uint8 {
    // 요소의 종류가 같다.
    Kind,
    // 태그가 있다.
    Tag,
    // 기본 커넥터가 이은 요소의 자손이다.
    ChildOfPrimary,
    // 이은 수의 범위다. 후보를 거르지 않는다.
    Count,
    // 안의 규칙을 모두 지난다.
    All,
    // 안의 규칙을 하나라도 지난다.
    Any
};

inline constexpr uint32 ControlRigConnectorRuleKindCount = 6;

} // namespace rocks
