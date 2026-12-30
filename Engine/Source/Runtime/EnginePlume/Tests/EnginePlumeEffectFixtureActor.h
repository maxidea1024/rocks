#pragma once

#include <Core/Memory/Allocator.h>
#include <World/Actor.h>

// PU5h3c 시험 틀 타입이다(EnginePlumeEffectFixture.h가 World에 등록한다).
namespace rocks::engine_plume_test {

// 효과 컴포넌트를 담는 Actor다.
class EffectFixtureActor final : public Actor {
    ROCKS_NATIVE_TYPE(EffectFixtureActor, Actor, 0x3d81c6a5f07e2b94ull, 0xb52e09d7c4a1683full)

public:
    explicit EffectFixtureActor(Allocator& allocator) noexcept : Actor(allocator) {
    }
};

} // namespace rocks::engine_plume_test
