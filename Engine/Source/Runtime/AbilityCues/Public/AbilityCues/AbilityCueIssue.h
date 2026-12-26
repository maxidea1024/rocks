#pragma once

#include <AbilityCues/AbilityCueList.h>
#include <Base/Types.h>
#include <Core/Optional.h>

namespace rocks {

// 연출 에셋의 잘못 하나다(Docs/Design/Abilities 8.5절). 편집기는 이 값으로 해당 칸을 표시하고,
// 쿠킹과 실행 사본 만들기는 Error로 알린다.
struct AbilityCueIssue {
    enum class Kind : uint8 {
        // 맡은 태그가 비었다.
        MissingTag,
        // 맡은 태그가 사전에 없다.
        UnknownTag,
        // 확률이 0과 1 사이가 아니다.
        BadChance,
        // 표면 종류가 62보다 크다.
        BadSurface,
        // 대상 태그의 조건에 사전에 없는 태그가 있다.
        UnknownConditionTag,
        // 대상 태그의 질의가 깨졌다.
        MalformedTagQuery,
        // 자리의 회전이나 크기가 유한하지 않다.
        BadPlacement,
        // 항목이 비었거나 읽지 못한다.
        UnreadableElement,
        // 항목이 스스로 찾은 잘못이다. problem이 그 설명이다.
        ElementRejected,
        // 연출 Actor의 클래스가 없다.
        UnknownActorClass,
        // 클래스가 AbilityCueActor의 파생이 아니다.
        NotACueActor,
        // 추상 클래스라 만들 수 없다.
        AbstractActorClass,
        // 연출 Actor의 시간이 0과 CueActorSettings::MaxTimeMs 사이가 아니다.
        BadActorTime,
        // 미리 만들 수가 CueActorSettings::MaxPreallocated보다 크다.
        TooManyPreallocated,
    };

    Kind kind = Kind::MissingTag;
    // 비면 에셋의 칸이고, 있으면 그 목록의 element번 항목이다.
    Optional<AbilityCueList> list{};
    uint32 element = 0;
    // 항목이 알린 영어 설명이다. 정적 문자열이거나 null이다.
    const char* problem = nullptr;
};

// 영어 설명이다(정적 문자열). 예: "the cue has no tag".
ROCKS_ABILITYCUES_API const char* DescribeAbilityCueIssue(AbilityCueIssue::Kind kind) noexcept;

// 목록의 영어 이름이다(정적 문자열). 비면 "asset"이다. 예: "started".
ROCKS_ABILITYCUES_API const char*
DescribeAbilityCueList(const Optional<AbilityCueList>& list) noexcept;

} // namespace rocks
