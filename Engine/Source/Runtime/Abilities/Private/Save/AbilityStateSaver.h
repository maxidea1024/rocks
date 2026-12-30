#pragma once

#include <Abilities/Save/AbilitySaveOptions.h>
#include <Abilities/Save/AbilitySaveState.h>
#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/HashMap.h>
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
    // 붙어 있는 효과 하나다.
    struct Entry {
        const ActiveEffect* effect = nullptr;
        // 저장할 쌓인 수다.
        uint32 stacks = 0;
        bool saved = false;
        // 저장할 때 AbilitySaveState::effects 안의 번호다.
        uint32 place = 0;
    };

    Result<void> Check() const noexcept;
    Result<void> SaveAttributes(AbilitySaveState& out) const noexcept;
    // 저장하지 않는 AbilityKit만 가진 묶음인지다. 그 AbilityKit을 다시 줄 때 처음 값으로 붙는다.
    bool IsOnlyOfUnsavedKits(ObjectHandle set) const noexcept;
    Result<void> SaveTags(AbilitySaveState& out) const noexcept;
    Result<void> SaveEffects(AbilitySaveState& out) noexcept;
    // 저장할 효과인지다. 오류: 할당 실패.
    Result<bool> Wants(const ActiveEffect& effect) noexcept;
    // 붙어 있는 효과를 붙은 순서로 entries에 적고 저장할지를 정한다. 오류: 할당 실패.
    Result<void> ChooseEffects() noexcept;
    // 저장하지 않는 AbilityKit이 건 몫과, 저장하지 않는 효과가 떨어질 때 함께 떨어질 몫을 뺀다. 그
    // AbilityKit과 효과는 돌아오지 않으므로 남겨 두면 떼어 줄 것이 없다. 오류: 할당 실패.
    Result<void> LeaveOutLinked() noexcept;
    // 번호가 serial인 효과의 쌓인 수를 stacks만큼 줄인다. 남는 것이 없으면 저장하지 않고 leaving에
    // 더한다.
    void LoseShare(uint64 serial, uint32 stacks, Array<uint32>& leaving) noexcept;
    Result<void> SaveEffect(const Entry& entry, AbilitySavedEffect& out) const noexcept;
    Result<void> SaveAbilities(AbilitySaveState& out) noexcept;
    // 저장하지 않는 AbilityKit이 준 능력인지다.
    bool IsOfUnsavedKit(uint64 ability) const noexcept;
    // 준 효과와 능력을 out 안의 번호로 적는다.
    Result<void> SaveKits(AbilitySaveState& out) const noexcept;

    const AbilitySystemComponent& component_;
    AbilitySystemState& state_;
    const AbilitySaveOptions& options_;
    Allocator* allocator_;
    Array<Entry> entries_;
    // 효과의 번호에서 entries_의 자리를 찾는다.
    HashMap<uint64, uint32> places_;
    // 저장한 능력의 번호에서 AbilitySaveState::abilities 안의 번호를 찾는다.
    HashMap<uint64, uint32> abilityPlaces_;
    // 에셋이 없어 저장하지 못한 것의 수다.
    uint32 effectsWithoutAsset_ = 0;
    uint32 abilitiesWithoutAsset_ = 0;
    uint32 kitsWithoutAsset_ = 0;
};

} // namespace detail
} // namespace rocks
