#pragma once

#include <Base/Types.h>

namespace rocks {

// 효과 에셋의 잘못 하나다(Docs/Design/Abilities 3.6절). 편집기는 이 값으로 해당 칸을 표시하고,
// 쿠킹과 실행 사본 만들기는 Error로 알린다.
struct AbilityEffectIssue {
    // 잘못이 있는 자리다.
    enum class Part : uint8 {
        Effect,
        Duration,
        MaxDuration,
        Period,
        // item은 목록 안의 번호다.
        Modifier,
        OverflowEffect,
        Rule,
        Execution,
        Cue,
    };

    enum class Kind : uint8 {
        // 칸이 비었거나 가리키는 객체를 읽지 못한다.
        Unreadable,
        // 패키지의 대표 에셋이 아니라 에셋 id가 없다.
        NotMainAsset,
        // Timed인데 기간이 없다.
        MissingDuration,
        // 어느 레벨에서나 같은 기간이나 주기가 하한(AbilityMinimumSeconds)보다 짧다.
        TooShort,
        // Instant인데 주기가 있다.
        InstantPeriod,
        // Instant인데 쌓는다.
        InstantStacking,
        // clearOnOverflow가 denyOverflow 없이 켜져 있다. 그러면 아무 일도 하지 않는다.
        ClearWithoutDeny,
        // 쌓이는 수에 한도가 없는데 넘침 칸(overflowEffects·denyOverflow·clearOnOverflow)을 쓴다.
        OverflowWithoutLimit,
        // 넘침 효과가 자기 자신이다.
        OverflowIntoItself,
        // 변경에 크기가 없다.
        MissingMagnitude,
        // 단계가 0부터 9까지가 아니다.
        InvalidChannel,
        // 수치가 비었다.
        MissingAttribute,
        // 등록되지 않은 묶음 클래스다.
        UnknownAttributeSet,
        // 등록된 타입이지만 수치 묶음이 아니다.
        NotAttributeSet,
        // 묶음에 그런 수치가 없다.
        UnknownAttribute,
        // 사전에 없는 태그가 있다.
        UnknownTag,
        // 태그 질의의 모양이 깨졌다.
        MalformedTagQuery,
        // 행을 골랐는데 커브 테이블이 비었다.
        MissingCurveTable,
        // 커브 테이블에 그런 행이 없다.
        MissingCurveRow,
        // 유한하지 않은 수가 있다.
        NotFinite,
        // CallerMagnitude에 태그도 이름도 없다.
        MissingCallerKey,
        // 같은 종류의 규칙이 앞에 있다.
        DuplicateRule,
        // Instant인데 붙어 있는 동안에만 듣는 규칙이 있다.
        InstantRule,
        // 칸을 하나도 채우지 않은 질의다. 아무것도 고르지 않는다.
        EmptyQuery,
        // 주기 효과가 다른 효과를 지우려 한다.
        PeriodicRemoveOther,
        // 함께 떨어져야 하는 두 효과 가운데 하나가 즉시 효과다.
        InstantLink,
        // 적용하거나 실행할 때마다 자기 자신을 이어서 적용한다.
        LinkIntoItself,
        // 효과가 주는 태그가 자기 태그 조건을 깬다.
        RuleBreaksItself,
        // 규칙이 스스로 찾은 잘못이다. problem에 설명이 있다.
        RuleRejected,
        // 규칙이나 직접 짠 조건, 계산의 클래스가 실행 객체를 만들지 않는다.
        NoRuntimeRule,
        // CalculatedMagnitude에 계산이 없다.
        MissingCalculation,
        // 실행 항목에 계산도 이어지는 효과도 없다.
        EmptyExecution,
        // 즉시 효과도 주기 효과도 아닌데 실행 항목이 있다.
        ExecutionNeverRuns,
        // 실행 계산이 읽지 않는 수치를 고치려 한다.
        UncapturedAttribute,
        // 연출 신호에 태그가 없다.
        MissingCueTag,
        // 연출 신호의 maxLevel이 minLevel보다 작다.
        InvalidCueLevels,
        // 한 규칙이 같은 능력을 두 번 준다.
        DuplicateAbility,
        // 취소할 능력의 태그가 하나도 없다. 그대로 두면 모든 능력을 취소한다.
        EmptyCancel,
        // 실행할 때 취소하라는데 실행하지 않는 효과다.
        CancelNeverRuns,
    };

    friend constexpr bool operator==(const AbilityEffectIssue&,
                                     const AbilityEffectIssue&) noexcept = default;

    Kind kind = Kind::Unreadable;
    Part part = Part::Effect;
    uint32 item = 0;
    // RuleRejected의 영어 설명이다(정적 문자열). 나머지는 null이다.
    const char* problem = nullptr;
};

// 바뀌지 않는 기간과 주기의 하한(초)이다. 이보다 짧으면 시간이 앞으로 가지 않는 일정이 생길 수
// 있다(4.4절).
inline constexpr float AbilityMinimumSeconds = 0.001f;

// 영어 설명이다(정적 문자열). 예: "the curve table has no such row".
ROCKS_ABILITIES_API const char* DescribeAbilityEffectIssue(AbilityEffectIssue::Kind kind) noexcept;

// 위와 같고, 규칙이 스스로 찾은 잘못이면 그 설명이다. 알릴 때는 이것을 쓴다.
ROCKS_ABILITIES_API const char*
DescribeAbilityEffectIssue(const AbilityEffectIssue& issue) noexcept;

// 자리의 영어 이름이다. 예: "modifier".
ROCKS_ABILITIES_API const char* AbilityEffectPartName(AbilityEffectIssue::Part part) noexcept;

} // namespace rocks
