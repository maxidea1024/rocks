#pragma once

#include <Base/Types.h>

namespace rocks::abilities_fixture {

// TestCueActor가 불린 함수다.
enum class TestCueActorCall : uint8 {
    Awake,
    Enable,
    Disable,
    Started,
    Active,
    Executed,
    Removed,
    Recycle,
    Destroy,
};

} // namespace rocks::abilities_fixture
