#pragma once

#include "../AbilitySystemState.h"
#include "../ActiveEffect.h"

#include <Abilities/AbilityTemplateSet.h>
#include <Abilities/Save/AbilityRestoreReport.h>
#include <Abilities/Save/AbilitySaveState.h>
#include <Abilities/Save/AbilityStateLease.h>
#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>

namespace rocks::detail {

// 컴포넌트의 능력 상태를 저장한 것으로 바꾼다(Docs/Design/Abilities 10.3절). 준비가 끝날 때까지는
// 아무것도 바꾸지 않는다.
//
// 사용 예:
//   return AbilityStateRestorer(state, saved, lease, allocator).Run();
//
// 계약: saved와 lease는 Run이 끝날 때까지 산다. 게임 코드가 도는 동안에도 그렇다.
class AbilityStateRestorer {
public:
    AbilityStateRestorer(AbilitySystemState& state, const AbilitySaveState& saved,
                         const AbilityStateLease& lease, Allocator& allocator) noexcept;
    ~AbilityStateRestorer();

    AbilityStateRestorer(const AbilityStateRestorer&) = delete;
    AbilityStateRestorer& operator=(const AbilityStateRestorer&) = delete;

    // 오류: AbilitySystemComponent::RestoreState와 같다.
    Result<AbilityRestoreReport> Run() noexcept;

private:
    using Inhibition = ActiveEffect::Inhibition;

    // 저장한 효과 하나다. 저장한 순서와 짝이 맞는다.
    struct Item {
        // 목록에 넣기 전의 것이다.
        UniquePtr<ActiveEffect> prepared;
        // 목록에 넣은 것이다. 뺀 효과면 null이다. 목록의 Lock이 있어 지워도 자리는 남는다.
        ActiveEffect* effect = nullptr;
        // 크기를 셈했다.
        bool calculated = false;
    };

    // --- 준비. 실패하면 바꾼 것이 없다 ---

    Result<void> Check() const noexcept;
    Result<void> Prepare() noexcept;
    // 되돌리지 못하는 효과면 item을 비워 둔다. 오류: 할당 실패, 규칙이 낸 오류.
    Result<void> PrepareEffect(const AbilitySavedEffect& saved,
                               const SharedPtr<const AbilityTemplateSet>& templates,
                               Item& item) noexcept;
    // 기간과 주기를 적는다. 오류: 셈하지 못하면 InvalidArgument(까닭은 로그에 있다).
    Result<void> PrepareTimes(const AbilitySavedEffect& saved, ActiveEffect& effect) const noexcept;
    // 돌아오지 않는 효과가 떨어질 때 함께 떨어질 몫을 뺀다. 오류: 할당 실패.
    Result<void> LeaveOutLinked() noexcept;
    Result<void> PrepareLinks() noexcept;
    // 저장한 효과 owner의 position번째 짝이 쓸 수 있는 것인지다.
    bool IsUsableLink(usize owner, usize position) const noexcept;

    // --- 바꾸기. 되돌리지 않는다 ---

    // 앞의 것을 모두 버린다. 게임 코드를 부른다.
    void RemoveCurrent() noexcept;
    void RestoreTags() noexcept;
    void RestoreAttributes() noexcept;
    void AttachEffects() noexcept;
    // 크기를 셈했고 억제되지 않은 효과가 가진 것을 준다.
    void Give(Item& item) noexcept;
    // 앞에서 셈하지 못한 효과를 다시 셈해 준다. 끝까지 셈하지 못하면 뺀다.
    void GiveRemaining() noexcept;
    // 알리지 않고 뺀다. 붙은 적이 없는 것이다. 준 것은 없거나 부르는 쪽이 거두었다. 함께 떨어질
    // 효과의 몫도 뺀다.
    void Drop(Item& item) noexcept;
    // 함께 떨어질 효과가 빠져 쌓인 수를 stacks만큼 줄인다. 남는 것이 없으면 뺀다.
    void LoseStacks(Item& item, uint32 stacks) noexcept;
    void SettleAttributes() noexcept;
    // 살아 있는 수치를 듣지 않는 효과의 크기를 돌아온 수치로 다시 셈한다.
    void RefreshMagnitudes() noexcept;
    void AttachRules() noexcept;
    // 억제가 정해진 효과의 연출 신호를 켠다.
    void RestoreCues() noexcept;
    void TellRestored() noexcept;
    void GiveAbilities() noexcept;
    // 반환: 받았는지다. 거짓이면 까닭은 로그에 있다.
    Result<bool> GiveAbility(const AbilitySavedAbility& saved) noexcept;

    AbilitySystemState& state_;
    ActiveEffectList& list_;
    const AbilitySaveState& saved_;
    const AbilityStateLease& lease_;
    Allocator* allocator_;
    // 저장한 때로 삼는 지금(초)이다.
    double now_ = 0.0;
    Array<Item> items_;
    AbilityRestoreReport report_{};
};

} // namespace rocks::detail
