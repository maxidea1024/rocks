#pragma once

#include <Base/Types.h>

namespace rocks {

// FontFace 에셋의 잘못이다(Docs/Design/Font 4.3.1절). 꺼져 있어 쓰지 않는 값도 본다. 켜는 순간
// 쓰이기 때문이다.
enum class FontFaceIssue : uint8 {
    // ascent 재정의가 −100–100 밖이다.
    AscentOutOfRange,
    // descent 재정의가 −100–100 밖이다.
    DescentOutOfRange,
    // 취소선 높이가 0–100 밖이다.
    StrikeHeightOutOfRange,
    // 거리장 해상도가 8–256 밖이거나 재정의 방식이 모르는 값이다.
    InvalidDistanceField,
};

// 영어 설명이다(정적 문자열). 예: "the ascent override is outside -100 to 100".
ROCKS_FONT_API const char* DescribeFontFaceIssue(FontFaceIssue issue) noexcept;

} // namespace rocks
