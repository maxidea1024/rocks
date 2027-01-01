#pragma once

#include <Base/Types.h>

namespace rocks {

// Font 에셋의 잘못 하나다(Docs/Design/Font 4.3.1절). 편집기는 이 값으로 해당 칸을 표시하고,
// 쿠킹과 실행은 이런 글꼴을 거부한다.
struct FontIssue {
    enum class Kind : uint8 {
        // 기본 typeface에 entry가 없다.
        EmptyDefaultTypeface,
        // 보조 typeface가 null이거나 읽지 못하거나 entry가 없다.
        EmptySubTypeface,
        // 앞의 entry와 이름이 같다.
        RepeatedEntryName,
        // face가 비었거나 읽지 못한다.
        UnreadableFace,
        // 하위 face 번호가 음수이거나 그 파일에 없다.
        SubFaceOutOfRange,
        // face의 하위 face 수를 몰라 번호를 검사하지 못했다. 잘못이 아니라 알림이다.
        SubFaceCountUnknown,
        // 배율이 유한하지 않거나 0 이하다.
        ScalingNotPositive,
        // 문자 구간이 거꾸로이거나 U+10FFFF를 넘는다.
        InvalidCharacterRange,
        // 언어 이름이 비었다.
        EmptyCulture,
        // 앞의 언어와 같다.
        RepeatedCulture,
        // 기본 크기가 1–1000 밖이다.
        DefaultSizeOutOfRange,
        // 페이지 텍스처가 비었거나 읽지 못한다.
        UnreadablePage,
        // 문자가 없는 페이지를 가리킨다.
        CharacterPageOutOfRange,
        // 문자 칸의 자리나 크기가 음수다.
        NegativeCharacterBox,
        // codePointMap의 항목이 U+10FFFF를 넘거나 없는 문자를 가리킨다.
        InvalidCodePointMapping,
        // 미리 구운 글꼴의 metric이 유한하지 않다.
        MetricNotFinite,
        // 문자의 advance가 유한하지 않다.
        CharacterMetricNotFinite,
        // pageInfos의 수가 pages와 다르거나(item 0) 크기가 1보다 작다.
        PageInfoMismatch,
        // 문자 칸이 페이지를 벗어난다.
        CharacterOutsidePage,
        // distanceFieldRadius가 음수이거나 유한하지 않다.
        InvalidDistanceFieldRadius,
        // 페이지 텍스처의 원본 크기가 구웠을 때와 다르다. 페이지를 함께 쓰는 다른 글꼴을 다시 구운
        // 것이다. 원본이 있는 에디터에서만 본다.
        PageSizeChanged,
        // 크기는 같고 원본 화소가 구웠을 때와 다르다. 페이지를 손질했을 수도 있으므로 잘못이 아니라
        // 알림이다.
        PageContentChanged,
    };

    enum class Part : uint8 {
        // 글꼴 전체의 칸이다. item은 0이다.
        Font,
        DefaultTypeface,
        FallbackTypeface,
        // subTypeface가 그 번호다.
        SubTypeface,
        // 미리 구운 문자 표와 페이지다.
        Prebaked,
    };

    friend constexpr bool operator==(const FontIssue&, const FontIssue&) noexcept = default;

    Kind kind = Kind::EmptyDefaultTypeface;
    Part part = Part::Font;
    // part가 SubTypeface일 때 CompositeFontDesc::subTypefaces의 번호다. 그 밖은 0이다.
    uint32 subTypeface = 0;
    // 잘못이 있는 목록(entries, characterRanges, cultures, pages, pageInfos,
    // characters) 안의 번호다.
    // codePointMap이면 code point다. 목록이 아니면 0이다.
    uint32 item = 0;
};

// 에셋을 거부해야 하는 잘못인지다. 알림(SubFaceCountUnknown, PageContentChanged)만 거짓이다.
constexpr bool IsFontError(FontIssue::Kind kind) noexcept {
    return kind != FontIssue::Kind::SubFaceCountUnknown &&
           kind != FontIssue::Kind::PageContentChanged;
}

// 영어 설명이다(정적 문자열). 예: "the default typeface has no entries".
ROCKS_FONT_API const char* DescribeFontIssue(FontIssue::Kind kind) noexcept;

// 영어 이름이다(정적 문자열). 예: "sub typeface".
ROCKS_FONT_API const char* FontIssuePartName(FontIssue::Part part) noexcept;

} // namespace rocks
