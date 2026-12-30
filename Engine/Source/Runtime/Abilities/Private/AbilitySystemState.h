#pragma once

#include "AbilityCueList.h"
#include "AbilityInputBinder.h"
#include "AbilityKitList.h"
#include "AbilityList.h"
#include "AbilityWatchList.h"
#include "ActiveEffectList.h"
#include "AttributeTable.h"
#include "EventWatchKey.h"
#include "Script/AbilityScriptWatches.h"
#include "StartingAssetList.h"
#include "TagCountMap.h"
#include "TagEffectResponder.h"
#include "TagWatchKey.h"

#include <Abilities/AbilityEffectEvent.h>
#include <Abilities/AbilityEvent.h>
#include <Abilities/AbilityEventData.h>
#include <Abilities/AttributeChange.h>
#include <Abilities/ConfirmAnswer.h>
#include <Abilities/Save/AbilityStateLease.h>
#include <Abilities/TagCountChange.h>
#include <Base/Types.h>
#include <Core/Math/RandomStream.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Optional.h>

namespace rocks {

class AbilitySystemComponent;

namespace detail {

// AbilitySystemComponent가 World에 있는 동안의 상태다. 컴포넌트가 등록될 때 만들고 떠날 때 닫는다.
// 알림을 보내는 동안에는 그쪽도 함께 쥔다.
class ROCKS_ABILITIES_API AbilitySystemState : public EnableSharedFromThis<AbilitySystemState> {
public:
    // Flush 한 번이 보내는 알림의 한도다. 넘으면 감시자들이 서로를 끝없이 부르는 것이다.
    static constexpr uint32 MaxNotifications = 1024;

    // Flush 한 번이 효과의 태그 조건을 다시 보고 태그가 거는 효과를 다시 맞추는 횟수의 한도다.
    // 넘으면 지운 효과와 새 효과가 서로를 끝없이 부르는 것이다.
    static constexpr uint32 MaxReviews = 1024;

    // 알림을 버린 뒤 태그를 가진 동안 도는 능력을 지금 태그에 맞추는 횟수의 한도다. 그 능력들이
    // 서로의 태그를 걸고 풀면 끝나지 않는다.
    static constexpr uint32 MaxDropReviews = 16;

    // 어떤 효과의 알림이든 받는 등록의 번호다.
    static constexpr uint64 AnyEffect = 0;
    static constexpr uint64 AnyAbility = 0;

    // 저장한 상태로 바꾸는 차례다(10.3절).
    enum class RestorePhase : uint8 {
        None,
        // 앞의 것을 버리고 저장한 것을 넣는다. 다시 세기와 알림을 멈추고, 효과와 능력을 새로 받지
        // 않는다.
        Replacing,
        // 규칙과 연출에 알린다. 다시 세지만 태그와 수치의 알림은 모아 둔다.
        Attaching,
        // 모은 알림을 보내고 능력을 준다.
        Giving,
    };

    // dictionary가 null이면 태그를 쓰지 않는 World다. world가 null이면 효과를 적용하지 못한다.
    AbilitySystemState(AbilitySystemComponent& component, const tags::TagDictionary* dictionary,
                       const SharedPtr<AbilityWorldState>& world, Allocator& allocator) noexcept;

    AbilitySystemComponent& Component() const noexcept {
        return component_;
    }

    AttributeTable& Attributes() noexcept {
        return attributes_;
    }

    const AttributeTable& Attributes() const noexcept {
        return attributes_;
    }

    // 태그 사전이 없으면 null이다.
    TagCountMap* Tags() noexcept {
        return tags_.HasValue() ? &tags_.Value() : nullptr;
    }

    const TagCountMap* Tags() const noexcept {
        return tags_.HasValue() ? &tags_.Value() : nullptr;
    }

    ActiveEffectList& Effects() noexcept {
        return effects_;
    }

    const ActiveEffectList& Effects() const noexcept {
        return effects_;
    }

    AbilityCueList& Cues() noexcept {
        return cues_;
    }

    // 받은 능력이다.
    AbilityList& Abilities() noexcept {
        return abilities_;
    }

    const AbilityList& Abilities() const noexcept {
        return abilities_;
    }

    // 받은 AbilityKit이다(11.2.1절).
    AbilityKitList& Kits() noexcept {
        return kits_;
    }

    const AbilityKitList& Kits() const noexcept {
        return kits_;
    }

    // 효과를 쓰지 못하는 World거나 World를 떠났으면 null이다.
    const SharedPtr<AbilityWorldState>& WorldState() const noexcept {
        return world_;
    }

    // 플레이어의 입력에 이은 것이다(6.7절).
    AbilityInputBinder& Input() noexcept {
        return input_;
    }

    // 컴포넌트가 시작할 때 걸 효과와 받을 능력이다.
    StartingAssetList& StartingAssets() noexcept {
        return startingAssets_;
    }

    const StartingAssetList& StartingAssets() const noexcept {
        return startingAssets_;
    }

    // World 상태에서 돌아온 컴포넌트가 시작할 때 쓸 에셋이다(10.3절). 그런 컴포넌트가 아니면
    // 비었다.
    Optional<AbilityStateLease>& ReceivedLease() noexcept {
        return receivedLease_;
    }

    // 시작할 때 쓸 에셋의 읽기가 모두 끝났는지다.
    bool IsReadyToStart() const noexcept {
        return startingAssets_.IsFinished() && tagEffects_.IsFinished() &&
               (!receivedLease_.HasValue() || receivedLease_.Value().IsFinished());
    }

    // 태그가 거는 효과다.
    TagEffectResponder& TagEffects() noexcept {
        return tagEffects_;
    }

    const TagEffectResponder& TagEffects() const noexcept {
        return tagEffects_;
    }

    AbilityWatchList<AttributeKey, AttributeChange>& AttributeWatches() noexcept {
        return attributeWatches_;
    }

    AbilityWatchList<TagWatchKey, TagCountChange>& TagWatches() noexcept {
        return tagWatches_;
    }

    // 붙은 효과의 번호로 건다. AnyEffect면 이 컴포넌트의 효과 알림을 모두 받는다.
    AbilityWatchList<uint64, AbilityEffectEvent>& EffectWatches() noexcept {
        return effectWatches_;
    }

    // 능력의 알림은 모두 AnyAbility로 건다.
    AbilityWatchList<uint64, AbilityEvent>& AbilityWatches() noexcept {
        return abilityWatches_;
    }

    AbilityWatchList<EventWatchKey, AbilityEventData>& EventWatches() noexcept {
        return eventWatches_;
    }

    // 확인을 기다리는 쪽이다. 번호는 취소만 듣는지다.
    AbilityWatchList<bool, ConfirmAnswer>& ConfirmWatches() noexcept {
        return confirmWatches_;
    }

    // Sparks에 준 감시 객체다(9.4절).
    AbilityScriptWatches& ScriptWatches() noexcept {
        return scriptWatches_;
    }

    // 입력이 눌려 있는 동안 World가 프레임마다 TickInput을 부르게 한다. 이미 그러면 아무 일도 하지
    // 않는다. 오류: 능력을 쓰지 못하는 World면 NotReady, 할당 실패.
    Result<void> ListForInput() noexcept;

    // 이벤트가 끊긴 입력을 떼고, World가 멈추지 않았으면 누르고 있는 동안 되풀이하는 능력을 다시
    // 시작해 본다. 게임 코드를 부른다.
    void TickInput(bool paused) noexcept;

    // 다시 저장한 에셋의 새 사본으로 바꾼다(3.7절). 게임 코드를 부른다.
    void FollowTemplates() noexcept;

    // TickInput을 계속 불러야 하는지다. 거짓이면 ListForInput을 다시 부를 때까지 부르지 않는다.
    bool KeepsInputTick() noexcept;

    void SetRestorePhase(RestorePhase phase) noexcept {
        restorePhase_ = phase;
    }

    bool IsRestoring() const noexcept {
        return restorePhase_ != RestorePhase::None;
    }

    // 저장한 상태로 바꾸었다.
    void MarkRestored() noexcept {
        restored_ = true;
    }

    // 지금 상태를 저장해도 되는지다. 시작하지도 복구하지도 않았으면 아직 처음 효과를 걸지 않았다.
    bool HasStateToSave() const noexcept {
        return restored_ || abilities_.HasBegun();
    }

    // 효과와 능력을 새로 받지 않는 동안이다.
    bool IsReplacing() const noexcept {
        return restorePhase_ == RestorePhase::Replacing;
    }

    // 돌아온 효과를 규칙과 연출에 알리는 동안이다.
    bool IsAttachingRestored() const noexcept {
        return restorePhase_ == RestorePhase::Attaching;
    }

    // 알림을 보내는 가운데인지다.
    bool IsFlushing() const noexcept {
        return flushing_;
    }

    // 컴포넌트가 World를 떠났다.
    bool IsClosed() const noexcept {
        return closed_;
    }

    // 이 컴포넌트의 난수다. World::Seed와 컴포넌트로 정해진다. 처음 쓸 때 시작한다.
    RandomStream& Random() noexcept;

    void NotifyEffect(const AbilityEffectEvent& event) noexcept;
    void NotifyAbility(const AbilityEvent& event) noexcept;
    // 끝난 효과에 건 등록을 푼다.
    void ReleaseEffectWatches(uint64 serial) noexcept;

    // 바뀐 태그의 조건을 다시 보고, 바뀐 수치를 다시 센 뒤 알린다. 오류는 AttributeTable::Settle과
    // 같다.
    Result<void> Settle() noexcept;

    // 복구한 효과의 태그 조건을 다시 보고 모든 수치를 다시 센다. Settle과 달리 게임 코드를 부르지
    // 않는다. 다른 컴포넌트의 알림은 복구가 끝난 뒤에 간다. 오류:
    // AttributeTable::EvaluateRestored와 같다.
    Result<void> EvaluateRestored() noexcept;

    // 모인 알림을 차례로 보낸다. 태그가 바뀌었으면 태그 조건이 있는 효과를 먼저 다시 보고
    // (ActiveEffectList::ReviewConditions), 태그가 거는 효과를 맞추고(TagEffectResponder::Review),
    // 태그 조건이 있는 변경을 다시 센다. 태그의 알림은 그 태그로 스스로 시작하는 능력이 먼저
    // 받는다(AbilityList::OnTagChanged). 보내는 가운데나 묶음의 hook 안에서 부르면 바깥의 것이
    // 이어서 보낸다. 수치를 다시 세는 가운데면 끝난 뒤에 보낸다.
    void Flush() noexcept;

    // 컴포넌트가 World를 떠난다. 능력은 부르는 쪽이 먼저 닫는다(AbilityList::Close).
    void Close() noexcept;

    // 다시 세기가 끝나기를 기다리는 동안 AttributeSolver가 쓴다.
    SharedPtr<AbilitySystemState> waitingHold;
    AbilitySystemState* waitingNext = nullptr;

private:
    // 미룬 변경을 붙이고, 받은 태그가 바뀌었으면 변경의 태그 조건을 다시 본다. 반환: 한 일이
    // 있는지다.
    bool RefreshConditions() noexcept;
    // 태그 조건으로 달라진 수치를 다시 센다. 실패하면 Error를 남기고 다음에 다시 센다.
    void SettleConditions() noexcept;
    // 다음 태그의 변화를 능력과 감시자에 알린다. 능력이 태그를 바꿨으면 감시자를 부르기 전에
    // review를 부른다. 반환: 알릴 것이 있었는지다.
    template <class Review>
    bool NotifyTag(const Review& review) noexcept;
    bool NotifyAttribute() noexcept;
    // 남은 알림을 버린다. 반환: 버린 것이 있었는지다.
    bool DropNotifications() noexcept;

    AbilitySystemComponent& component_;
    AttributeTable attributes_;
    Optional<TagCountMap> tags_;
    AbilityWatchList<AttributeKey, AttributeChange> attributeWatches_;
    AbilityWatchList<TagWatchKey, TagCountChange> tagWatches_;
    AbilityWatchList<uint64, AbilityEffectEvent> effectWatches_;
    AbilityWatchList<uint64, AbilityEvent> abilityWatches_;
    AbilityWatchList<EventWatchKey, AbilityEventData> eventWatches_;
    AbilityWatchList<bool, ConfirmAnswer> confirmWatches_;
    AbilityScriptWatches scriptWatches_;
    AbilityCueList cues_;
    ActiveEffectList effects_;
    StartingAssetList startingAssets_;
    Optional<AbilityStateLease> receivedLease_;
    TagEffectResponder tagEffects_;
    AbilityList abilities_;
    AbilityInputBinder input_;
    AbilityKitList kits_;
    SharedPtr<AbilityWorldState> world_;
    Optional<RandomStream> random_;
    // 태그 조건을 마지막으로 본 때의 TagCountMap::Revision이다.
    uint64 conditionRevision_ = 0;
    RestorePhase restorePhase_ = RestorePhase::None;
    bool flushing_ = false;
    bool closed_ = false;
    bool restored_ = false;
    // AbilityWorldState::inputUsers에 있다.
    bool listedForInput_ = false;
};

} // namespace detail
} // namespace rocks
