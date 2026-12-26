#pragma once

#include "EffectSpecState.h"

#include <Abilities/AbilityCueEvent.h>
#include <Abilities/AbilityCueParameters.h>
#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/HashMap.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Tags/TagId.h>
#include <World/WorldTypes.h>

namespace rocks::detail {

class AbilitySystemState;
struct AbilityWorldState;

// 컴포넌트에 켜져 있는 연출 신호다(Docs/Design/Abilities 8.2절). 신호 태그마다 켠 수를 세어 마지막
// 것이 사라질 때만 Removed를 보낸다. 켜져 있는 동안 대상은 그 태그를 갖는다.
//
// 켜기는 둘로 나뉜다. TryAdd는 세기만 하고 실패할 수 있다. 모두 되면 Start가 신호를 보낸다. 끌 때도
// Remove로 센 뒤 Finish가 보낸다. 그래서 가운데서 실패한 적용은 신호를 남기지 않는다.
class AbilityCueList {
public:
    AbilityCueList(AbilitySystemState& owner, const SharedPtr<AbilityWorldState>& world,
                   Allocator& allocator) noexcept;

    // tag를 하나 더 켠다. 신호는 보내지 않는다. 오류: 태그 사전이 없으면 Unsupported, 수가 넘치면
    // Overflow, 할당 실패. 실패하면 그대로다.
    Result<void> TryAdd(tags::TagId tag) noexcept;

    // 하나를 끈다. 신호는 보내지 않는다. 할당하지 않는다.
    void Remove(tags::TagId tag) noexcept;

    // spec의 신호가 켜졌다고 Started와 Active를 보낸다. TryAdd 뒤에 부른다. again이 거짓이면 이미
    // 보인 신호는 다시 보내지 않는다.
    void Start(const EffectSpecState& spec, bool again) noexcept;

    // 저장한 상태에서 돌아온 spec의 신호다(10.3절). 이미 켜져 있던 것이라 Active만 보낸다. TryAdd
    // 뒤에 부른다.
    void Restore(const EffectSpecState& spec) noexcept;

    // spec의 신호 가운데 이제 켠 것이 없는 것의 Removed를 보낸다. Remove 뒤에 부른다.
    void Finish(const EffectSpecState& spec) noexcept;

    // spec이 한 번 실행되었다. magnitudes는 신호마다, 그 신호가 보내는 수치에 실제로 한 크기의
    // 합이다.
    void Execute(const EffectSpecState& spec, Span<const float> magnitudes) noexcept;

    // --- 코드가 보내는 신호 ---

    // 한 번 보낸다. 태그는 사전에 있어야 한다.
    void Execute(tags::TagId tag, const AbilityCueParameters& parameters) noexcept;

    // 켜고 Started와 Active를 보낸다. 반환: 끌 때 쓰는 번호. 오류는 TryAdd와 같다.
    Result<uint64> Add(tags::TagId tag, const AbilityCueParameters& parameters) noexcept;

    // 오류: 없는 번호면 NotFound.
    Result<void> Remove(uint64 serial) noexcept;

    uint32 RemapHandles(ActorRegenerationRemap remap, void* user) noexcept;

    // 컴포넌트가 떠난다. 보이던 신호마다 Removed를 보낸다. 이 뒤로 효과는 Remove를 부르지 않는다.
    void Close() noexcept;

private:
    // 코드가 켠 신호다.
    struct Added {
        uint64 serial = 0;
        tags::TagId tag{};
        AbilityCueParameters parameters{};
    };

    // spec은 신호와 함께 보낼 효과의 값이다. 코드가 보내면 null이다. 태그 사전이 없는 World는
    // 신호의 태그를 모르므로 보내지 않는다.
    void Send(AbilityCueEvent event, tags::TagId tag, const AbilityCueParameters& parameters,
              const EffectSpecState* spec) noexcept;
    // 보이는 것으로 적고 Active를 보낸다.
    void SendActive(tags::TagId tag, const AbilityCueParameters& parameters,
                    const EffectSpecState* spec) noexcept;
    void SendStart(tags::TagId tag, const AbilityCueParameters& parameters,
                   const EffectSpecState* spec) noexcept;
    // 켠 것이 없으면 Removed를 보낸다.
    void SendEnd(tags::TagId tag, const AbilityCueParameters& parameters,
                 const EffectSpecState* spec) noexcept;

    AbilitySystemState& owner_;
    SharedPtr<AbilityWorldState> world_;
    // 켠 수다. 0이 되어도 남긴다. 그래서 끄기가 할당하지 않는다.
    HashMap<uint32, uint32> counts_;
    // Started를 보내고 Removed는 보내지 않은 신호다. counts_만큼 자리를 잡아 둔다.
    Array<tags::TagId> shown_;
    Array<Added> added_;
    uint64 nextSerial_ = 1;
};

} // namespace rocks::detail
