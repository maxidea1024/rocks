#pragma once

#include <Base/Types.h>

namespace rocks {

// AbilityKit 에셋의 잘못 하나다(Docs/Design/Abilities 11.2.1절). 편집기는 이 값으로 해당 칸을
// 표시하고, 쿠킹과 실행 사본 만들기는 Error로 알린다.
struct AbilityKitIssue {
    enum class Kind : uint8 {
        // 수치 묶음의 클래스가 비었다.
        MissingSet,
        // 등록되지 않은 클래스다.
        UnknownSet,
        // AttributeSet에서 파생하지 않았다.
        NotAnAttributeSet,
        // 추상 클래스라 만들 수 없다.
        AbstractSet,
        // 앞의 항목과 같거나 상속으로 이어졌거나 같은 기반의 수치를 가진 클래스다. 컴포넌트는 그
        // 둘을 함께 갖지 못한다.
        RepeatedSet,
        // 처음 값을 줄 수치가 그 클래스에 없다.
        UnknownAttribute,
        // 처음 값이 유한하지 않다.
        InitialNotFinite,
        // 효과가 비었거나 읽지 못한다.
        UnreadableEffect,
        // 능력이 비었거나 읽지 못한다.
        UnreadableAbility,
        // 효과나 능력이 패키지의 대표 에셋이 아니다. 저장이 가리킬 수 없다.
        NotMainAsset,
        // 레벨이 유한하지 않다.
        LevelNotFinite,
        // 입력 태그가 사전에 없다.
        UnknownTag,
    };

    enum class Part : uint8 {
        AttributeSet,
        Effect,
        Ability,
    };

    friend constexpr bool operator==(const AbilityKitIssue&,
                                     const AbilityKitIssue&) noexcept = default;

    Kind kind = Kind::MissingSet;
    Part part = Part::AttributeSet;
    // part의 목록 안의 번호다.
    uint32 item = 0;
};

// 영어 설명이다(정적 문자열). 예: "the attribute set class is abstract".
ROCKS_ABILITIES_API const char* DescribeAbilityKitIssue(AbilityKitIssue::Kind kind) noexcept;

// 영어 이름이다(정적 문자열). 예: "attribute set".
ROCKS_ABILITIES_API const char* AbilityKitPartName(AbilityKitIssue::Part part) noexcept;

} // namespace rocks
