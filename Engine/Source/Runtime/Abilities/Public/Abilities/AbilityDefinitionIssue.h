#pragma once

#include <Base/Types.h>

namespace rocks {

// 능력 정의의 잘못 하나다(Docs/Design/Abilities 6.1절). 편집기는 이 값으로 해당 칸을 표시하고,
// 쿠킹과 실행 사본 만들기는 Error로 알린다.
struct AbilityDefinitionIssue {
    enum class Kind : uint8 {
        // 클래스를 고르지 않았다.
        MissingClass,
        // 등록되지 않은 클래스다. 모듈이나 스크립트가 빠졌다.
        UnknownClass,
        // Ability의 파생이 아니다.
        NotAnAbility,
        // 추상 클래스라 만들 수 없다. Ability 자신도 그렇다.
        AbstractClass,
        // 클래스에 그 이름의 필드가 없다.
        UnknownParameter,
        // 필드가 그 종류의 값을 받지 않는다.
        ParameterType,
        // 객체를 가리키는 값이다. 에셋은 World의 객체를 가리키지 못한다.
        ParameterObject,
        // 사전에 없는 태그다.
        UnknownTag,
        // 태그 질의가 깨졌다.
        MalformedTagQuery,
        // 시작마다 새 객체를 만드는 능력에 retrigger를 켰다. 끝낼 것이 없다.
        RetriggerPerExecution,
        // 효과가 비었거나 읽지 못한다.
        UnreadableEffect,
        // 패키지의 대표 에셋이 아닌 효과다. 같은 효과인지 가릴 수 없다.
        NotMainAsset,
        // 효과의 이름이 비었다.
        MissingEffectName,
        // 앞의 항목과 이름이 같다.
        RepeatedEffectName,
        // 비용이 즉시 효과가 아니다.
        LastingCost,
        // 비용에 더하기가 아닌 변경이 있다. 낼 수 있는지를 미리 알 수 없다.
        CostOperation,
        // 비용에 실행 계산이 있다. 낼 수 있는지를 미리 알 수 없다.
        CostExecution,
        // 재사용 대기가 즉시 효과다. 붙어 있지 않으니 막지 못한다.
        InstantCooldown,
        // 재사용 대기가 태그를 주지 않는다. 대기가 걸리지 않는다.
        CooldownWithoutTags,
        // cooldown이 없는데 cooldownTags가 있다.
        CooldownTagsWithoutEffect,
        // 쌓는 대기 효과에 정의가 태그를 더한다. 같은 대기를 쓰는 다른 능력이 쌓으면 사라진다.
        StackingCooldownTags,
        // 비용이나 재사용 대기에 확률 규칙이 있다. 물을 때마다 답이 바뀐다.
        UncertainEffect,
        // triggers 항목의 태그가 비었다.
        MissingTriggerTag,
        // 앞의 triggers 항목과 태그가 같다. 둘 다 소유자의 태그를 들으면 한쪽이 다른 쪽의 상위
        // 태그인 것도 그렇다. 태그 하나를 얻고 두 번 시작한다.
        RepeatedTrigger,
        // TagAdded나 TagPresent의 태그나 그 하위 태그가 ownedTags에 있다. 스스로 태그를 쥐어 끝나지
        // 않거나 시작이 또 시작을 부른다.
        TriggerHoldsItself,
        // TagAdded나 TagPresent의 태그나 그 상위 태그가 activation.ignored에 있다. 태그를 얻은 순간
        // 스스로 막힌다.
        TriggerBlocksItself,
        // passive인데 TagPresent가 있다. 태그가 없을 때 돌아야 하는지가 어긋난다.
        PassiveWhilePresent,
    };

    enum class Part : uint8 {
        Ability,
        Parameters,
        AbilityTags,
        CancelAbilities,
        BlockAbilities,
        OwnedTags,
        Activation,
        Source,
        Target,
        Triggers,
        Effects,
        Cost,
        Cooldown,
        CooldownTags,
        ExtraCues,
    };

    friend constexpr bool operator==(const AbilityDefinitionIssue&,
                                     const AbilityDefinitionIssue&) noexcept = default;

    Kind kind = Kind::MissingClass;
    Part part = Part::Ability;
    // Parameters면 멤버, Effects와 Triggers면 항목의 번호다. Cost면 그 효과의 변경이나 실행 항목의
    // 번호다. 아니면 0이다.
    uint32 item = 0;
};

// 영어 설명이다(정적 문자열). 예: "no ability class is chosen".
ROCKS_ABILITIES_API const char*
DescribeAbilityDefinitionIssue(AbilityDefinitionIssue::Kind kind) noexcept;

// 칸의 이름이다(정적 문자열). 예: "parameters".
ROCKS_ABILITIES_API const char*
AbilityDefinitionPartName(AbilityDefinitionIssue::Part part) noexcept;

} // namespace rocks
