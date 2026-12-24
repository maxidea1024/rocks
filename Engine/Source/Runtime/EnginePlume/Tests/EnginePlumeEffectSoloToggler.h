#pragma once

#include <Core/Memory/Allocator.h>
#include <EnginePlume/EffectComponent.h>
#include <Object/ObjectHandle.h>
#include <World/SceneComponent.h>
#include <World/World.h>

// PU5h3c 시험 틀 타입이다(EnginePlumeEffectFixture.h가 World에 등록한다).
namespace rocks::engine_plume_test {

// 자기 OnTick(단계는 World::SetTickPhase)에서 대상 효과의 forceSolo를 한 번 바꾼다(프레임 중간
// 전환 — PUD188).
class EffectSoloToggler final : public SceneComponent {
    ROCKS_NATIVE_TYPE(EffectSoloToggler, SceneComponent, 0x5c0e93b4a7f21d86ull,
                      0xe7a3046b9d2c5f18ull)

public:
    explicit EffectSoloToggler(Allocator& allocator) noexcept : SceneComponent(allocator) {
        PrimaryTick().tick = true;
    }

    void OnTick(const TickContext&) noexcept override {
        if (!pending) {
            return;
        }

        pending = false;
        const bool wanted = solo;
        (void)GetWorld().With<EffectComponent>(target, [wanted](EffectComponent& effect) noexcept {
            (void)effect.SetForceSolo(wanted);
        });
    }

    ObjectHandle target;
    bool pending = false;
    bool solo = false;
};

} // namespace rocks::engine_plume_test
