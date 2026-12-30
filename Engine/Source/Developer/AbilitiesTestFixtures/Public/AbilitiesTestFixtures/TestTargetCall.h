#pragma once

#include <Base/InitializerList.h>
#include <Base/Types.h>

namespace rocks::abilities_fixture {

// TestTargetActor가 받은 호출이다.
enum class TestTargetCall : uint8 {
    Start,
    Stop,
    Aim,
    Collect,
    Awake,
    Enable,
};

} // namespace rocks::abilities_fixture
