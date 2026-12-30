#pragma once

#include <Meta/Annotations.h>
#include <World/Actor.h>

namespace rocks::script_world_fixture {

// 시험 World 객체가 되부르는 Actor다. Sparks가 재정의한다.
ROCKS_CLASS(WorldOnly, ScriptType, ScriptExtensible)
class ROCKS_SCRIPTWORLDTESTFIXTURES_API ScriptSystemAsker : public Actor {
    ROCKS_GENERATED_BODY()

public:
    explicit ScriptSystemAsker(Allocator& allocator) noexcept : Actor(allocator) {
    }

    ROCKS_FUNCTION(ScriptOverridable) virtual int32 ReceiveAsk() noexcept {
        return 0;
    }
};

} // namespace rocks::script_world_fixture
