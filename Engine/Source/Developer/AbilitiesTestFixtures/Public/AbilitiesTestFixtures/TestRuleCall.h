#pragma once

#include <Base/Types.h>

namespace rocks::abilities_fixture {

// 규칙의 실행 객체가 받은 호출의 종류다.
enum class TestRuleCall : uint8 {
    CreateState,
    CanApply,
    Attached,
    Applied,
    Executed,
    InhibitionChanged,
    Removed,
};

} // namespace rocks::abilities_fixture
