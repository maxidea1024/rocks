#pragma once

#include <Abilities/Ability.h>
#include <Base/Types.h>
#include <Core/Memory/Allocator.h>
#include <Core/Text/Name.h>
#include <Meta/Annotations.h>

namespace rocks::abilities_fixture {

// 게임이 만든 능력이다. 받은 호출을 TestAbilityProbe에 알린다. 그것이 없으면 아무 일도 하지 않는
// 능력이다.
ROCKS_CLASS()
class ROCKS_ABILITIESTESTFIXTURES_API TestAbility final : public Ability {
    ROCKS_GENERATED_BODY()

public:
    explicit TestAbility(Allocator& allocator) noexcept : Ability(allocator) {
    }

    ~TestAbility() noexcept;

    bool CanActivate(const AbilityActivationContext& context,
                     AbilityActivationReasons& reasons) const noexcept override;
    Result<void> PrepareCost(AbilityEffectSpec& cost) const noexcept override;
    Result<void> PrepareCooldown(AbilityEffectSpec& cooldown) const noexcept override;
    bool CanPayExtraCost() const noexcept override;
    void PayExtraCost() noexcept override;
    void OnActivate(const AbilityActivationContext& context) noexcept override;
    void OnEnd(bool cancelled) noexcept override;
    void OnGranted() noexcept override;
    void OnRemoved() noexcept override;
    void OnAvatarSet() noexcept override;
    void OnInputPressed() noexcept override;
    void OnInputReleased() noexcept override;

    // --- AbilityDefinition의 parameters가 쓰는 값 ---

    ROCKS_PROPERTY(Edit, Category = "Test") int32 power = 1;
    ROCKS_PROPERTY(Edit, Category = "Test") Name label;
    // OnActivate의 끝에서 스스로 끝낸다.
    ROCKS_PROPERTY(Edit, Category = "Test") bool endsAtOnce = false;

    // 이 객체가 시작한 횟수다.
    ROCKS_NATIVE() uint32 activations = 0;
};

} // namespace rocks::abilities_fixture
