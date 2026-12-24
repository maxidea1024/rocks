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
    };

    enum class Part : uint8 {
        Ability,
        Parameters,
        AbilityTags,
        CancelAbilities,
        BlockAbilities,
        OwnedTags,
        Activation,
    };

    friend constexpr bool operator==(const AbilityDefinitionIssue&,
                                     const AbilityDefinitionIssue&) noexcept = default;

    Kind kind = Kind::MissingClass;
    Part part = Part::Ability;
    // Parameters면 멤버의 번호다. 아니면 0이다.
    uint32 item = 0;
};

// 영어 설명이다(정적 문자열). 예: "no ability class is chosen".
ROCKS_ABILITIES_API const char*
DescribeAbilityDefinitionIssue(AbilityDefinitionIssue::Kind kind) noexcept;

// 칸의 이름이다(정적 문자열). 예: "parameters".
ROCKS_ABILITIES_API const char*
AbilityDefinitionPartName(AbilityDefinitionIssue::Part part) noexcept;

} // namespace rocks
