#pragma once

#include <Abilities/Save/AbilitySaveOptions.h>
#include <Abilities/Save/AbilitySaveState.h>
#include <Base/Types.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>

namespace rocks {

class AbilitySystemComponent;

namespace detail {

class AbilitySystemState;
struct ActiveEffect;

// 컴포넌트의 능력 상태를 저장 값으로 옮긴다(Docs/Design/Abilities 10.2절). 게임을 바꾸지 않고 게임
// 코드를 부르지 않는다.
//
// 사용 예:
//   return AbilityStateSaver(component, state, options, allocator).Run();
class AbilityStateSaver {
public:
    AbilityStateSaver(const AbilitySystemComponent& component, AbilitySystemState& state,
                      const AbilitySaveOptions& options, Allocator& allocator) noexcept;

    // 오류: AbilitySystemComponent::SaveState와 같다.
    Result<AbilitySaveState> Run() noexcept;

private:
    Result<void> Check() const noexcept;
    Result<void> SaveAttributes(AbilitySaveState& out) const noexcept;
    Result<void> SaveTags(AbilitySaveState& out) const noexcept;
    Result<void> SaveEffects(AbilitySaveState& out) noexcept;
    // 저장할 효과인지다. 오류: 할당 실패.
    Result<bool> Wants(const ActiveEffect& effect) noexcept;
    Result<void> SaveEffect(const ActiveEffect& effect, AbilitySavedEffect& out) const noexcept;
    Result<void> SaveAbilities(AbilitySaveState& out) noexcept;

    const AbilitySystemComponent& component_;
    AbilitySystemState& state_;
    const AbilitySaveOptions& options_;
    Allocator* allocator_;
    // 에셋이 없어 저장하지 못한 것의 수다.
    uint32 effectsWithoutAsset_ = 0;
    uint32 abilitiesWithoutAsset_ = 0;
};

} // namespace detail
} // namespace rocks
