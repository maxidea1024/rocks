#pragma once

#include <Core/Memory/Allocator.h>
#include <World/SceneComponent.h>

// PU5h3c 시험 틀 타입이다(EnginePlumeEffectFixture.h가 World에 등록한다).
namespace rocks::engine_plume_test {

// OnTick을 받는 부착 부모다(UsePrerequisites 선행 — 단계는 World::SetTickPhase로 바꾼다).
class EffectFixtureParent final : public SceneComponent {
    ROCKS_NATIVE_TYPE(EffectFixtureParent, SceneComponent, 0x9a4f17e2c8b05d63ull,
                      0x26d8e1b7f0c34a95ull)

public:
    explicit EffectFixtureParent(Allocator& allocator) noexcept : SceneComponent(allocator) {
        PrimaryTick().tick = true;
    }
};

} // namespace rocks::engine_plume_test
