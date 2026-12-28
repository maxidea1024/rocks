#pragma once

#include <Abilities/AbilityEffectQuery.h>
#include <Abilities/AttributeCapture.h>
#include <Abilities/EffectAbilityGrantTemplate.h>
#include <Abilities/EffectCancelWhen.h>
#include <Abilities/EffectCueTemplate.h>
#include <Abilities/EffectDurationPolicy.h>
#include <Abilities/EffectExecutionTemplate.h>
#include <Abilities/EffectLinkTemplate.h>
#include <Abilities/EffectMagnitudeTemplate.h>
#include <Abilities/EffectModifierTemplate.h>
#include <Abilities/EffectPeriodInhibition.h>
#include <Abilities/EffectRuntimeCondition.h>
#include <Abilities/EffectRuntimeRule.h>
#include <Abilities/EffectStackDuration.h>
#include <Abilities/EffectStackExpiration.h>
#include <Abilities/EffectStackPeriod.h>
#include <Abilities/EffectStacking.h>
#include <Abilities/LeveledValueTemplate.h>
#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Optional.h>
#include <Core/Text/String.h>
#include <Object/AssetId.h>
#include <Tags/ResolvedTagRequirements.h>
#include <Tags/TagIdSet.h>

namespace rocks {

// 효과 에셋 하나의 실행 값이다(Docs/Design/Abilities 3.4절). AbilityTemplateSet이 갖고, 만든 뒤에는
// 바뀌지 않는다. 칸의 뜻은 AbilityEffect와 같다.
struct AbilityEffectTemplate {
    AbilityEffectTemplate(const tags::TagDictionary& dictionary, Allocator& allocator) noexcept
        : name(allocator), modifiers(allocator), executions(allocator), captures(allocator),
          overflowEffects(allocator), assetTags(dictionary, allocator),
          grantedTags(dictionary, allocator), owningTags(dictionary, allocator),
          applicationTags(dictionary, allocator), ongoingTags(dictionary, allocator),
          removalTags(dictionary, allocator), conditions(allocator), immunity(allocator),
          removeOther(allocator), onApplied(allocator), onCompleteAlways(allocator),
          onExpired(allocator), onRemovedEarly(allocator), grantedAbilities(allocator),
          blockedAbilities(dictionary, allocator), cancelWith(dictionary, allocator),
          cancelWithout(dictionary, allocator), rules(allocator), cues(allocator) {
    }

    bool IsInstant() const noexcept {
        return durationPolicy == EffectDurationPolicy::Instant;
    }

    bool HasPeriod() const noexcept {
        return !period.IsZero();
    }

    // 같은 효과인지는 이것으로 가른다(ABD4).
    AssetId asset{};
    // 에셋의 이름이다(로그). 이름이 없는 대표 에셋이면 에셋 id다.
    String name;

    EffectDurationPolicy durationPolicy = EffectDurationPolicy::Instant;
    // Timed면 늘 있다.
    Optional<EffectMagnitudeTemplate> duration;
    Optional<EffectMagnitudeTemplate> maxDuration;

    LeveledValueTemplate period{};
    bool executeOnApply = true;
    EffectPeriodInhibition periodInhibition = EffectPeriodInhibition::Continue;

    Array<EffectModifierTemplate> modifiers;
    // 즉시 효과이거나 주기가 있을 때만 있다.
    Array<EffectExecutionTemplate> executions;
    // 크기들과 실행 계산이 읽는 수치다. 겹치지 않는다.
    Array<AttributeCapture> captures;

    EffectStacking stacking = EffectStacking::None;
    uint32 stackLimit = 0;
    EffectStackDuration stackDuration = EffectStackDuration::Refresh;
    EffectStackPeriod stackPeriod = EffectStackPeriod::Restart;
    EffectStackExpiration stackExpiration = EffectStackExpiration::Clear;
    bool scaleByStacks = true;
    // 같은 AbilityTemplateSet 안의 번호다.
    Array<uint32> overflowEffects;
    bool denyOverflow = false;
    bool clearOnOverflow = false;

    // 엔진이 주는 규칙의 값이다(5.2절). 그 규칙이 없으면 빈 값이다.
    tags::TagIdSet assetTags;
    tags::TagIdSet grantedTags;
    // 위의 둘을 합친 것이다. 질의가 본다.
    tags::TagIdSet owningTags;
    tags::ResolvedTagRequirements applicationTags;
    tags::ResolvedTagRequirements ongoingTags;
    tags::ResolvedTagRequirements removalTags;
    Optional<LeveledValueTemplate> chance;
    // 직접 짠 조건이다. 빈 포인터는 없다.
    Array<UniquePtr<EffectRuntimeCondition>> conditions;
    // 이것에 맞는 적용을 막는다.
    Array<AbilityEffectQuery> immunity;
    // 적용할 때 이것에 맞는 다른 효과를 지운다.
    Array<AbilityEffectQuery> removeOther;
    // 이어지는 효과다(5.8절). 번호는 같은 AbilityTemplateSet 안의 것이다.
    Array<EffectLinkTemplate> onApplied;
    bool copyCallerData = false;
    Array<uint32> onCompleteAlways;
    Array<uint32> onExpired;
    Array<uint32> onRemovedEarly;
    // 능력을 다루는 규칙이다(5.9절).
    Array<EffectAbilityGrantTemplate> grantedAbilities;
    tags::TagIdSet blockedAbilities;
    // 둘 다 비었으면 취소하지 않는다.
    tags::TagIdSet cancelWith;
    tags::TagIdSet cancelWithout;
    EffectCancelWhen cancelWhen = EffectCancelWhen::Applied;
    // 게임이 만든 규칙이다. 빈 포인터는 없다.
    Array<UniquePtr<EffectRuntimeRule>> rules;

    Array<EffectCueTemplate> cues;
    bool cueNeedsModifier = true;
    bool suppressStackCues = false;
    // 저장에 담는다(10.1절).
    bool savable = true;
};

} // namespace rocks
