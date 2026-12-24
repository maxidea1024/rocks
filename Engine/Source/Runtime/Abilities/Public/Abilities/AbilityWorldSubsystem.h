#pragma once

#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Core/TypeKey.h>
#include <World/Subsystem.h>
#include <World/World.h>

namespace rocks {

namespace detail {
struct AbilityWorldState;
} // namespace detail

// World 하나의 능력 체계다(Docs/Design/Abilities 4.4절). 효과의 주기와 끝을 시각 순서로 처리한다.
// 자리는 LateUpdate의 TickableSubsystems다. Abilities 모듈이 엔진의 World Subsystem 목록에 스스로
// 올리므로 게임이 할 일은 없다. 엔진 없이 만든 World에는 목록에 넣는다. 없으면 효과를 적용하지
// 못한다(NotReady).
//
// 사용 예(엔진 밖의 World):
//   const WorldSubsystemType types[] = {AbilityWorldSubsystem::Type()};
//   desc.subsystems = types;
//
// 스레드: World의 게임 스레드 전용이다.
class ROCKS_ABILITIES_API AbilityWorldSubsystem final : public WorldSubsystem {
public:
    // 이름 "AbilityWorldSubsystem"이다. 편집 World에는 만들지 않는다.
    static WorldSubsystemType Type() noexcept;

    explicit AbilityWorldSubsystem(Allocator& allocator) noexcept;
    ~AbilityWorldSubsystem() override;

    Result<void> Initialize(World& world) noexcept override;

    bool IsTickable() const noexcept override {
        return true;
    }

    void OnTick(World& world, const TickContext& context) noexcept override;

    // 이 모듈의 안쪽이다. 컴포넌트가 함께 쥔다.
    const SharedPtr<detail::AbilityWorldState>& State() const noexcept {
        return state_;
    }

private:
    Allocator* allocator_;
    SharedPtr<detail::AbilityWorldState> state_;
};

} // namespace rocks

ROCKS_DECLARE_NATIVE_TYPE_KEY(rocks::AbilityWorldSubsystem, ROCKS_ABILITIES_API)
