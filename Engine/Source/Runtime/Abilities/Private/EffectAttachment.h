#pragma once

#include "EffectSpecState.h"
#include "IAttributeDependent.h"

#include <Abilities/AbilityWatchHandle.h>
#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Core/Text/StringBuilder.h>
#include <Tags/TagIdSet.h>

namespace rocks::detail {

class AbilitySystemState;

// 붙은 효과의 적용 값 하나가 대상에 준 것이다(Docs/Design/Abilities 4.3절): 살아 있는 변경, 태그,
// 능력 막기, 켜 둔 연출 신호, 그리고 크기가 읽는 수치와 효과 밖의 것에 건 끈. 효과가 쌓이면 적용
// 값이 바뀌므로 새로 만들어 넣고 앞의 것을 뺀다.
//
// 사용 예:
//   if (auto given = next->Give(previous); !given) { return given; }   // 실패하면 그대로다
//   previous->Take();
//
// 계약: 없애기 전에 Take나 Release를 부른다. 수치는 dirty로 적기만 하므로 부른 쪽이 다시 센다. 연출
// 신호도 세기만 하므로 부른 쪽이 AbilityCueList의 Start와 Finish로 보낸다.
class EffectAttachment final : public IAttributeDependent {
public:
    // spec은 target에 맞춰 잡고 셈한 것이다. serial은 이것을 갖는 붙은 효과의 번호다.
    EffectAttachment(AbilitySystemState& target, const SharedPtr<EffectSpecState>& spec,
                     uint64 serial, Allocator& allocator) noexcept;
    ~EffectAttachment();

    EffectAttachment(const EffectAttachment&) = delete;
    EffectAttachment& operator=(const EffectAttachment&) = delete;

    const SharedPtr<EffectSpecState>& Spec() const noexcept {
        return spec_;
    }

    // 태그를 주고, 능력을 막고, 변경을 붙인다. 주기 효과의 변경은 실행할 때 바탕값을 바꾸므로
    // 붙이지 않는다. before가 있으면 그것의 변경과 같은 자리에 넣어 Override의 순서를 지킨다. 오류:
    // 할당 실패, 태그의 수가 넘치면 Overflow. 실패하면 준 것이 없다.
    Result<void> Give(const EffectAttachment* before) noexcept;

    // node에 붙은 id번 변경을 이것이 줬는지다.
    bool Gives(const AttributeNode& node, uint64 id) const noexcept {
        for (const Given& given : given_) {
            if (given.node == &node && given.id == id) {
                return true;
            }
        }

        return false;
    }

    // 준 것을 모두 뺀다. 할당하지 않는다.
    void Take() noexcept;

    // 끈만 푼다. 컴포넌트가 떠날 때 부른다. 변경은 합산에 남아 이 수치를 읽던 다른 컴포넌트의
    // 효과가 마지막 값을 지킨다(4.5절).
    void Release() noexcept;

    // 크기를 다시 셈한다. 준 변경은 그대로다. 실패가 이어지는 동안 Error는 한 번이다. 오류:
    // EffectSpecState::CalculateModifiers와 같다. 그때는 앞의 크기를 지킨다.
    Result<void> Recalculate() noexcept;

    // 셈한 크기를 준 변경에 옮긴다. 할당하지 않는다.
    void Push() noexcept;

    // 이제 셈할 수 있게 된 변경을 붙인다. 실패하면 Error를 남기고 다음에 다시 한다. 반환: 붙인 것이
    // 있는지다.
    bool GiveKnown() noexcept;

    // 대상에 없던 수치를 다시 잡고, 그것으로 달라진 크기를 옮기고, 셈하지 못했던 변경을 붙인다.
    // 대상에 묶음이 생겼을 때 부른다. 반환: 바뀐 것이 있는지다.
    bool AddMissing() noexcept;

    // owned는 지금 대상의 태그다. 태그 조건이 맞는지가 달라진 변경을 켜고 끈다.
    void RefreshConditions(const tags::TagIdSet& owned) noexcept;

    // --- IAttributeDependent ---

    Result<void> CollectOutputs(Array<AttributeNode*>& out) const noexcept override;
    void Refresh() noexcept override;
    Result<void> Describe(StringBuilderBase& out) const noexcept override;

private:
    // Effect().modifiers와 짝이 맞는다.
    struct Given {
        // 붙이지 않았으면 null이다. 대상의 AttributeTable이 갖는다.
        AttributeNode* node = nullptr;
        uint64 id = 0;
        bool active = false;
    };

    // 준 태그의 차례대로 index번째다. 효과의 것이 먼저, 이번 적용에만 더한 것이 다음이다.
    tags::TagId GrantedTag(usize index) const noexcept;
    usize GrantedCount() const noexcept;
    Result<void> GiveTags() noexcept;
    Result<void> GiveBlocks() noexcept;
    Result<void> GiveCues() noexcept;
    // 켠 신호를 모두 끈다. Give가 가운데서 실패했으면 켠 만큼이다.
    void TakeCues() noexcept;
    // 아직 붙이지 않은 변경 가운데 크기를 아는 것을 붙인다.
    Result<void> GiveModifiers(const EffectAttachment* before) noexcept;
    // 크기가 읽는 수치 가운데 아직 걸지 않은 것에 끈을 건다.
    Result<void> Watch() noexcept;
    // 직접 짠 크기가 기대는, 효과 밖의 것에 끈을 건다(5.5절).
    Result<void> WatchDependencies() noexcept;
    bool Matches(usize modifier, const tags::TagIdSet* owned) const noexcept;
    // 붙이지 않은 변경의 수다. known이면 그 가운데 셈한 것만 센다.
    usize CountUngiven(bool known) const noexcept;
    bool ReportGiven(const Result<void>& given, usize before) const noexcept;

    AbilitySystemState& target_;
    SharedPtr<EffectSpecState> spec_;
    uint64 serial_ = 0;
    Allocator* allocator_;
    Array<Given> given_;
    // 준 태그의 수다. Give가 가운데서 실패하면 준 만큼만 되돌린다.
    usize givenTags_ = 0;
    // 효과의 blockedAbilities로 능력을 막고 있다.
    bool givenBlocks_ = false;
    // 켠 신호 태그의 수다. 신호 목록의 차례대로 센다.
    usize givenCues_ = 0;
    // 끈을 건 수치다. spec_이 잡아 두어 이 객체보다 오래 산다.
    Array<AttributeNode*> reads_;
    Array<AbilityWatchHandle> dependencies_;
    SharedPtr<const EffectContributionSource> source_;
    // 지난 셈에 실패했고 이미 알렸다.
    bool failing_ = false;
};

} // namespace rocks::detail
