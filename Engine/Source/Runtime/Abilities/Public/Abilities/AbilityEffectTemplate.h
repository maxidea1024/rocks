#pragma once

#include <Abilities/AttributeCapture.h>
#include <Abilities/EffectCueTemplate.h>
#include <Abilities/EffectDurationPolicy.h>
#include <Abilities/EffectMagnitudeTemplate.h>
#include <Abilities/EffectModifierTemplate.h>
#include <Abilities/EffectPeriodInhibition.h>
#include <Abilities/EffectStackDuration.h>
#include <Abilities/EffectStackExpiration.h>
#include <Abilities/EffectStackPeriod.h>
#include <Abilities/EffectStacking.h>
#include <Abilities/LeveledValueTemplate.h>
#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Optional.h>
#include <Core/Text/String.h>
#include <Object/AssetId.h>

namespace rocks {

// 효과 에셋 하나의 실행 값이다(Docs/Design/Abilities 3.4절). AbilityTemplateSet이 갖고, 만든 뒤에는
// 바뀌지 않는다. 칸의 뜻은 AbilityEffect와 같다.
struct AbilityEffectTemplate {
    explicit AbilityEffectTemplate(Allocator& allocator) noexcept
        : name(allocator), modifiers(allocator), captures(allocator), overflowEffects(allocator),
          cues(allocator) {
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
    // 크기들이 읽는 수치다. 겹치지 않는다.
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

    Array<EffectCueTemplate> cues;
    bool cueNeedsModifier = true;
    bool suppressStackCues = false;
};

} // namespace rocks
