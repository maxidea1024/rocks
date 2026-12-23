#pragma once

#include <Base/Types.h>

namespace rocks::script_world_fixture {

// 시험 World 객체가 받은 부름이다.
enum class ScriptSystemCall : uint8 {
    FirstBound,
    FirstFrame,
    FirstReleased,
    // 놓은 첫 객체에 World가 없는 것을 둘째 객체가 보았다.
    FirstUnbound,
    SecondBound,
    SecondFrame,
    SecondReleased
};

} // namespace rocks::script_world_fixture
