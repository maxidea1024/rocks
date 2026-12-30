#pragma once

#include "../AbilitySystemState.h"
#include "../ActiveEffect.h"
#include "../GivenKit.h"

#include <Abilities/AbilityTemplateSet.h>
#include <Abilities/Save/AbilityRestoreReport.h>
#include <Abilities/Save/AbilitySaveState.h>
#include <Abilities/Save/AbilityStateLease.h>
#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Optional.h>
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
        // 이것을 받아들인 남은 효과다. 그러면 위의 둘은 null이다.
        const ActiveEffect* kept = nullptr;
        // 크기를 셈했다.
        bool calculated = false;
        // 쌓인 수를 저장한 것보다 줄였다.
        bool reduced = false;
        // 한도 때문에 줄인 수다.
        uint32 overLimit = 0;
    };

    // --- 준비. 실패하면 바꾼 것이 없다 ---

    Result<void> Check() const noexcept;
    // lease가 saved의 것이고 이 World의 태그로 읽은 것인지다.
    Result<void> CheckLease() const noexcept;
    Result<void> Prepare() noexcept;
    // 되돌리지 못하는 효과면 item을 비워 둔다. 오류: 할당 실패, 규칙이 낸 오류.
    Result<void> PrepareEffect(const AbilitySavedEffect& saved,
                               const SharedPtr<const AbilityTemplateSet>& templates,
                               Item& item) noexcept;
    // 기간과 주기를 적는다. 오류: 셈하지 못하면 InvalidArgument(까닭은 로그에 있다).
    Result<void> PrepareTimes(const AbilitySavedEffect& saved, ActiveEffect& effect) const noexcept;
    // 돌아오지 않는 AbilityKit이 건 몫과, 돌아오지 않는 효과가 떨어질 때 함께 떨어질 몫을 뺀다.
    // 오류: 할당 실패.
    Result<void> LeaveOutLinked() noexcept;
    // 저장한 effect번째 효과의 쌓인 수를 stacks만큼 줄인다. 남는 것이 없으면 빼고 leaving에 더한다.
    void LoseShare(usize effect, uint32 stacks, Array<usize>& leaving) noexcept;
    // 남은 쌓인 수를 지금 에셋의 한도까지 줄인다. 빠질 몫을 먼저 뺀 뒤에 부른다.
    void LimitStacks() noexcept;
    Result<void> PrepareLinks() noexcept;
    // 저장한 효과 owner의 position번째 짝이 쓸 수 있는 것인지다.
    bool IsUsableLink(usize owner, usize position) const noexcept;

    // savable을 끄고 받은 것은 그대로 남는다. 저장한 것이 그 번호를 쓰지 않고 그 수치 묶음을 함께
    // 갖게 먼저 넣는다. 자리는 부르는 쪽이 잡았다.
    void KeepUnsavable() noexcept;
    // 남는 것과 저장한 것을 받은 순서로 섞는다. 오류: 할당 실패.
    Result<void> OrderKits() noexcept;
    // AbilityKit을 만들고 그 수치 묶음을 붙인다. 효과는 붙은 수치만 잡으므로 효과보다 먼저다.
    // 실패하면 부르는 쪽이 UndoKitSets로 되돌린다. 오류: 할당 실패, 그 사이 컴포넌트가 떠났으면
    // NotReady.
    Result<void> PrepareKits() noexcept;
    Result<void> PrepareKit(const AbilitySavedKit& saved,
                            const SharedPtr<const AbilityTemplateSet>& templates,
                            SharedPtr<GivenKit>& out) noexcept;
    // 같은 에셋으로 지금 받아 둔 것이 있으면 그 번호다. 게임이 쥔 handle이 그대로 듣는다. 없으면 새
    // 번호다.
    uint64 KitSerial(AssetId asset) noexcept;
    Result<void> AttachKitSets(GivenKit& kit) noexcept;
    // type과 겹치는 다른 클래스의 묶음이 모두 곧 버릴 AbilityKit의 것이면 내려 둔다. 오류: 할당
    // 실패.
    Result<void> ParkConflicts(TypeId type) noexcept;
    // PrepareKits가 붙인 묶음을 떼고, 내려 둔 것을 다시 붙인다.
    void UndoKitSets() noexcept;
    // 저장한 index번째 AbilityKit이 준 것을 되돌리지 않는지다. 에셋이 없거나, 준 것이 없다면서
    // 준 것을 적은 잘못된 저장이다.
    bool LosesItems(usize index) const noexcept;
    void LeaveOutKits(Array<usize>& leaving) noexcept;
    // 준비한 효과의 번호를 AbilityKit에 적는다.
    void PrepareKitEffects() noexcept;
    // 저장한 효과 serial의 쌓인 수가 한도 때문에 lost만큼 줄어 left가 되었다. 그것을 나누어 가진
    // 쪽의 몫도 줄인다. 그러지 않으면 하나가 떠나며 남의 몫까지 뗀다.
    void CutShares(uint64 serial, uint32 left, uint32 lost) noexcept;
    // serial을 가진 몫의 합이다. 나중에 받은 AbilityKit부터 most까지 줄인다.
    uint64 TakeShares(uint64 serial, uint64 most) noexcept;

    // --- 바꾸기. 되돌리지 않는다 ---

    // 앞의 것을 버린다. 남는 AbilityKit이 건 효과는 붙은 채로 둔다. 게임 코드를 부른다.
    void RemoveCurrent() noexcept;
    // 붙은 효과마다 남길 쌓인 수를 적는다. 게임 코드를 부르지 않고 할당하지 않는다.
    void MarkKeptEffects() noexcept;
    // owner가 남으므로 함께 떨어질 효과에도 owner의 몫을 남긴다.
    void MarkKeptLinks(ActiveEffect& owner) noexcept;
    // owner가 받아들일 저장한 효과에도 있는 짝을 owner에서 뺀다. 그 짝은 저장한 것이 돌아온다.
    void LeaveOutSavedLinks(ActiveEffect& owner) noexcept;
    // 저장한 효과 saved의 짝이 owner의 짝 link를 대신하는지다. earlier는 owner의 앞에 있는 같은
    // 항목의 짝의 수다.
    bool IsLinkSaved(const ActiveEffect& saved, const ActiveEffect::LinkedEffect& link,
                     uint32 earlier) const noexcept;
    // 남은 효과가, 같은 자리에 쌓이는 저장한 효과를 받아들인다. 나머지는 남길 만큼만 남긴다.
    void MergeKeptEffects() noexcept;
    void Absorb(ActiveEffect& kept, Item& item) noexcept;
    // 함께 떨어질 효과였던 것을 남은 효과 serial이 받아들였으면 그 몫을 뺀다.
    void LoseAbsorbed(uint64 serial, uint32 stacks) noexcept;
    // 저장한 효과를 가리키던 번호를 남은 효과의 것으로 바꾼다.
    void Retarget(uint64 from, uint64 to) noexcept;
    // 남은 효과의 쌓인 수를 바꾸고 크기를 다시 셈한다. 알리지 않는다.
    void SetKeptStacks(ActiveEffect& effect, uint32 stacks) noexcept;
    void RestoreTags() noexcept;
    void RestoreAttributes() noexcept;
    void AttachEffects() noexcept;
    // 붙은 효과를 목록의 끝으로 옮긴다. 저장한 순서를 지킨다.
    void MoveToEnd(const ActiveEffect& effect) noexcept;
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
    // 반환: 번호다. 비었으면 받지 못했고 까닭은 로그에 있다.
    Result<Optional<uint64>> GiveAbility(const AbilitySavedAbility& saved) noexcept;
    // 저장한 ability번째 능력의 번호를 그것을 준 AbilityKit에 적는다.
    void NoteKitAbility(usize ability, uint64 serial) noexcept;
    // 게임 코드를 부른다.
    void FinishKits() noexcept;

    AbilitySystemState& state_;
    ActiveEffectList& list_;
    const AbilitySaveState& saved_;
    const AbilityStateLease& lease_;
    Allocator* allocator_;
    // 저장한 때로 삼는 지금(초)이다.
    double now_ = 0.0;
    Array<Item> items_;
    // 저장한 AbilityKit과 짝이 맞는다. 되돌리지 못하면 null이다.
    Array<SharedPtr<GivenKit>> kits_;
    // 남길 것과, kits_에서 null을 뺀 것이다. 앞의 것을 버린 뒤 컴포넌트의 목록이 된다.
    Array<SharedPtr<GivenKit>> nextKits_;
    // 복구해도 남는 것이다.
    Array<SharedPtr<GivenKit>> keptKits_;
    // PrepareKits가 붙인 묶음이다.
    Array<GivenKit::Set> attachedSets_;
    // 저장한 능력마다, 돌아오지 않는 AbilityKit이 준 것인지다.
    Array<bool> lostAbilities_;
    AbilityRestoreReport report_{};
};

} // namespace rocks::detail
