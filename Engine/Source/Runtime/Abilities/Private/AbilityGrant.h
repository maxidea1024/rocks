#pragma once

#include "AbilityInstance.h"
#include "EffectSpecState.h"

#include <Abilities/AbilityDefinitionTemplate.h>
#include <Abilities/AbilityTemplateLease.h>
#include <Abilities/AbilityTemplateSet.h>
#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Object/AssetId.h>
#include <Object/ObjectHandle.h>
#include <Object/TypeLease.h>
#include <PropertyBinding/PropertyBagObjectLink.h>
#include <Tags/TagId.h>
#include <Tags/TagIdSet.h>

namespace rocks::detail {

// 컴포넌트가 받은 능력 하나다(Docs/Design/Abilities 6.3절).
struct AbilityGrant : EnableSharedFromThis<AbilityGrant> {
    // 빼기로 했는지다. 뒤의 것일수록 세다.
    enum class Leaving : uint8 {
        No,
        // 준 효과가 거두었다. 도는 것이 끝나면 뺀다. 그 전에 효과가 다시 주면 남는다.
        TakenByEffect,
        // 도는 것이 끝나면 뺀다.
        WhenEnded,
        // 돌고 있어도 뺀다.
        Now,
    };

    AbilityGrant(const tags::TagDictionary& dictionary, Allocator& allocator) noexcept
        : tags(dictionary, allocator), dynamicTags(dictionary, allocator), callerValues(allocator),
          links(allocator), executions(allocator) {
    }

    // 사본이 준비된 뒤에만 부른다.
    const AbilityDefinitionTemplate& Definition() const noexcept {
        return templates->Ability(definition);
    }

    bool IsActive() const noexcept {
        if (primary && primary->IsActive()) {
            return true;
        }

        for (const SharedPtr<AbilityInstance>& instance : executions) {
            if (instance->IsActive()) {
                return true;
            }
        }

        return false;
    }

    // 새로 시작하지 않는다.
    bool IsLeaving() const noexcept {
        return leaving != Leaving::No;
    }

    // 이미 더 세게 빼기로 했으면 그대로다.
    void Leave(Leaving how) noexcept {
        leaving = leaving < how ? how : leaving;
    }

    uint64 serial = 0;
    AssetId asset{};
    float level = 1.0f;
    ObjectHandle sourceObject{};
    // 줄 때 더한 태그다. 준비되면 정의의 abilityTags도 든다.
    tags::TagIdSet tags;
    // 줄 때 더한 태그만이다. 다시 저장한 정의로 바꿀 때 tags를 다시 만든다.
    tags::TagIdSet dynamicTags;
    bool removeAfterActivation = false;
    // 듣는 입력이다. 비면 듣지 않는다.
    tags::TagId inputTag{};
    // 이 능력을 준 효과의 번호다. 같은 컴포넌트에 붙은 효과다. 효과가 준 것이 아니면 0이다.
    uint64 effectSerial = 0;
    // 그 효과에 쓰는 쪽이 넣은 크기다. 이 능력이 만드는 적용 값에 넣는다.
    Array<EffectSpecState::CallerValue> callerValues;

    AbilityTemplateLease lease{};
    SharedPtr<const AbilityTemplateSet> templates{};
    // templates 안의 능력 번호다.
    uint32 definition = AbilityTemplateSet::Root;
    // 다시 저장한 에셋의 새 사본과 그 안의 능력 번호다(3.7절). 도는 것이 모두 끝나면 이것으로
    // 바꾼다. 바꿀 것이 없으면 null이다.
    SharedPtr<const AbilityTemplateSet> nextTemplates{};
    uint32 nextDefinition = AbilityTemplateSet::Root;
    TypeLease type{};
    // 정의의 parameters를 객체에 쓰는 길이다.
    Array<PropertyBagObjectLink> links;

    // PerActor의 객체이거나, PerExecution의 조건을 묻는 객체다.
    SharedPtr<AbilityInstance> primary{};
    // 새 사본으로 바꾸는 동안 primary의 자리를 받을 객체다.
    SharedPtr<AbilityInstance> nextPrimary{};
    // PerExecution으로 도는 것들이다.
    Array<SharedPtr<AbilityInstance>> executions;

    // OnGranted를 불렀다. 그 뒤에만 OnRemoved를 부른다.
    bool prepared = false;
    // 능력을 읽어 태그를 모두 안다. 뺀 뒤에도 참이다.
    bool knowsTags = false;
    // Granted를 알렸다. 그 전에 스스로를 시작시키면 미룬다.
    bool granted = false;
    Leaving leaving = Leaving::No;
    // 받기를 기다리는 동안 취소되었다. 받아도 스스로 시작하지 않는다.
    bool startCancelled = false;
    // 스스로 다시 시작시킨 것이 기다린다. 그동안 또 시작시켜도 한 번이다.
    bool startWaiting = false;
    // 다시 시작시키려고 앞의 시작을 끝내는 중이다. 이때 온 시작은 지금 하려는 시작으로 된다.
    bool restarting = false;
    // 스스로 시작하려다 SetInhibited에 막혔다. 풀릴 때 다시 해 본다.
    bool heldBack = false;
    // TagPresent의 태그가 생기거나 사라진 알림을 버렸다. 지금 태그에 맞춰야 한다.
    bool missedTags = false;
    // 그 가운데 생긴 알림이 있다. 이때만 새로 시작한다.
    bool missedGain = false;
    // inputTag가 눌려 있다. 받은 뒤에 누른 것만이다.
    bool inputPressed = false;
    // inputPressed가 바뀌었는데 아직 시작하거나 알리지 않았다.
    bool inputChanged = false;
    // 마지막 시작이 오류로 끝났고 그것을 이미 남겼다.
    bool startFailed = false;
    // scriptReturnFrame에 스크립트가 돌아오기를 기다렸다가 이어 간 횟수다(9.1절).
    uint32 scriptReturns = 0;
    uint64 scriptReturnFrame = 0;
    // 목록에서 빠졌다.
    bool gone = false;
};

} // namespace rocks::detail
