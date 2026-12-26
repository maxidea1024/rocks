#pragma once

#include <Abilities/EffectCue.h>
#include <Abilities/EffectDurationPolicy.h>
#include <Abilities/EffectExecutionEntry.h>
#include <Abilities/EffectMagnitude.h>
#include <Abilities/EffectModifier.h>
#include <Abilities/EffectPeriodInhibition.h>
#include <Abilities/EffectRule.h>
#include <Abilities/EffectStackDuration.h>
#include <Abilities/EffectStackExpiration.h>
#include <Abilities/EffectStackPeriod.h>
#include <Abilities/EffectStacking.h>
#include <Abilities/LeveledValue.h>
#include <AssetRuntime/Package.h>
#include <Base/Types.h>
#include <Meta/Annotations.h>
#include <Object/ObjectRefArray.h>
#include <Object/ObjectRefs.h>

namespace rocks {

// 수치와 태그를 바꾸는 효과다(UE UGameplayEffect — Docs/Design/Abilities 3.1절). 코드가 없는
// 데이터이고, 실행에는 BuildAbilityTemplateSet으로 만든 사본을 쓴다. 시간 값은 초다.
//
// 예: 10초 동안 1초마다 체력을 5씩 깎는 화상은 durationPolicy = Timed, duration = 10, period = 1,
// modifiers = [health Add −5]다.
//
// 스레드: 에셋 객체 Registry의 소유 스레드 전용이다.
ROCKS_CLASS(ScriptType)
class ROCKS_ABILITIES_API AbilityEffect final : public Asset {
    ROCKS_GENERATED_BODY()

public:
    explicit AbilityEffect(Allocator& allocator) noexcept
        : modifiers(allocator), executions(allocator), overflowEffects(allocator), rules(allocator),
          cues(allocator) {
    }

    // --- 기간 ---

    ROCKS_PROPERTY(Edit, Category = "Duration")
    EffectDurationPolicy durationPolicy = EffectDurationPolicy::Instant;
    // Timed인 효과가 붙어 있는 시간이다.
    ROCKS_PROPERTY(Edit, Category = "Duration") ObjectRef<EffectMagnitude> duration;
    // 쌓여서 늘어난 기간도 이것을 넘지 않는다. 비면 끝없다.
    ROCKS_PROPERTY(Edit, Category = "Duration") ObjectRef<EffectMagnitude> maxDuration;

    // --- 주기 ---

    // 이 시간마다 변경을 바탕값에 실행한다. 0이면 주기가 없다.
    ROCKS_PROPERTY(Edit, Category = "Period") LeveledValue period;
    // 붙을 때도 한 번 실행한다.
    ROCKS_PROPERTY(Edit, Category = "Period") bool executeOnApply = true;
    ROCKS_PROPERTY(Edit, Category = "Period")
    EffectPeriodInhibition periodInhibition = EffectPeriodInhibition::Continue;

    // --- 변경 ---

    ROCKS_PROPERTY(Edit, Category = "Modifiers") ObjectRefArray<EffectModifier> modifiers;
    // 변경을 모두 한 뒤에 하는, 게임이 짠 계산이다. 즉시 효과와 주기 효과에만 둔다.
    ROCKS_PROPERTY(Edit, Category = "Modifiers") ObjectRefArray<EffectExecutionEntry> executions;

    // --- 쌓기 ---

    ROCKS_PROPERTY(Edit, Category = "Stacking") EffectStacking stacking = EffectStacking::None;
    // 쌓이는 수의 한도다. 0이면 끝없다.
    ROCKS_PROPERTY(Edit, Category = "Stacking") uint32 stackLimit = 0;
    ROCKS_PROPERTY(Edit, Category = "Stacking")
    EffectStackDuration stackDuration = EffectStackDuration::Refresh;
    ROCKS_PROPERTY(Edit, Category = "Stacking")
    EffectStackPeriod stackPeriod = EffectStackPeriod::Restart;
    ROCKS_PROPERTY(Edit, Category = "Stacking")
    EffectStackExpiration stackExpiration = EffectStackExpiration::Clear;
    // 크기에 쌓인 수를 곱한다.
    ROCKS_PROPERTY(Edit, Category = "Stacking") bool scaleByStacks = true;
    // 한도를 넘게 쌓으려 할 때 대상에 적용하는 효과다.
    ROCKS_PROPERTY(Edit, Category = "Stacking") ObjectRefArray<AbilityEffect> overflowEffects;
    // 한도에서 더 쌓으려는 적용을 거절한다. 기간도 새로 하지 않는다.
    ROCKS_PROPERTY(Edit, Category = "Stacking") bool denyOverflow = false;
    // 거절할 때 쌓인 것도 모두 지운다. denyOverflow와 함께 켠다.
    ROCKS_PROPERTY(Edit, Category = "Stacking") bool clearOnOverflow = false;

    // --- 규칙 ---

    // 태그, 받는 조건처럼 효과에 붙이는 것이다. 같은 종류는 하나만 둔다. 적은 순서는 결과를 바꾸지
    // 않는다.
    ROCKS_PROPERTY(Edit, Category = "Rules") ObjectRefArray<EffectRule> rules;

    // --- 연출 ---

    ROCKS_PROPERTY(Edit, Category = "Cues") ObjectRefArray<EffectCue> cues;
    // 변경이나 실행 계산이 있는데 수치를 하나도 바꾸지 못한 실행은 신호를 보내지 않는다. 둘 다 없는
    // 효과는 늘 보낸다.
    ROCKS_PROPERTY(Edit, Category = "Cues") bool cueNeedsModifier = true;
    // 쌓을 때마다 보내지 않고 처음 한 번만 보낸다.
    ROCKS_PROPERTY(Edit, Category = "Cues") bool suppressStackCues = false;

    // --- 저장 ---

    // AbilitySystemComponent::SaveState가 담는다. 오라처럼 다른 것이 계속 걸어 주는 효과는 끈다.
    ROCKS_PROPERTY(Edit, Category = "Save") bool savable = true;
};

} // namespace rocks
