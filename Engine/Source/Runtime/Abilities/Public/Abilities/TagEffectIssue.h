#pragma once

#include <Base/Types.h>

namespace rocks {

// 태그 효과 테이블의 잘못 하나다(Docs/Design/Abilities 5.7절). 편집기는 이 값으로 해당 칸을
// 표시하고, 쿠킹과 실행 사본 만들기는 Error로 알린다.
struct TagEffectIssue {
    enum class Kind : uint8 {
        // 항목이 비었거나 읽지 못한다.
        UnreadableEntry,
        // 두 태그가 모두 비었다.
        MissingTag,
        // 사전에 없는 태그다.
        UnknownTag,
        // 두 태그가 같거나 하나가 다른 하나의 하위다. 한 태그가 두 쪽에 모두 든다.
        RelatedTags,
        // 두 쪽 모두 효과가 없다.
        MissingEffect,
        // 태그가 없는 쪽에 효과가 있다. 걸릴 일이 없다.
        EffectWithoutTag,
        // 효과 칸이 비었거나 읽지 못한다.
        UnreadableEffect,
        // 패키지의 대표 에셋이 아니라 에셋 id가 없다.
        NotMainAsset,
        // 즉시 효과다. 뗄 수 없다.
        InstantEffect,
        // 효과가 주는 태그가 이 항목의 태그에 든다. 자기 수를 올려 떨어지지 않는다.
        EffectGrantsItsTag,
    };

    friend constexpr bool operator==(const TagEffectIssue&,
                                     const TagEffectIssue&) noexcept = default;

    Kind kind = Kind::UnreadableEntry;
    // 테이블 안의 항목 번호다.
    uint32 entry = 0;
};

// 영어 설명이다(정적 문자열). 예: "the entry has no tag".
ROCKS_ABILITIES_API const char* DescribeTagEffectIssue(TagEffectIssue::Kind kind) noexcept;

} // namespace rocks
