#pragma once

#include <Abilities/AbilityInputUse.h>
#include <Base/Types.h>

namespace rocks {

// 능력 입력 표의 잘못 하나다(Docs/Design/Abilities 6.7절). 편집기는 이 값으로 해당 칸을 표시하고,
// 쿠킹과 실행 사본 만들기는 Error로 알린다.
struct AbilityInputIssue {
    enum class Kind : uint8 {
        // 액션이 비었거나 읽지 못한다.
        UnreadableAction,
        // 액션에 id가 없어 가리킬 수 없다(InputAction::EffectiveId).
        ActionWithoutId,
        // 태그가 비었다.
        MissingTag,
        // 사전에 없는 태그다.
        UnknownTag,
        // 앞의 항목과 액션과 태그가 모두 같다.
        RepeatedEntry,
        // 취소가 확인과 같은 액션이다.
        CancelIsConfirm,
    };

    friend constexpr bool operator==(const AbilityInputIssue&,
                                     const AbilityInputIssue&) noexcept = default;

    Kind kind = Kind::UnreadableAction;
    // use가 Ability면 표 안의 항목 번호다. 아니면 0이다.
    uint32 entry = 0;
    AbilityInputUse use = AbilityInputUse::Ability;
};

// 영어 설명이다(정적 문자열). 예: "the entry has no tag".
ROCKS_ABILITIES_API const char* DescribeAbilityInputIssue(AbilityInputIssue::Kind kind) noexcept;

// 잘못이 있는 칸의 영어 이름이다(정적 문자열). 예: "confirm action".
ROCKS_ABILITIES_API const char* DescribeAbilityInputUse(AbilityInputUse use) noexcept;

} // namespace rocks
