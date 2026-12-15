#pragma once

#include <Core/Text/StringView.h>
#include <TextLayout/Utf8.h>

// 줄바꿈이 보는 공백 글자다(Docs/Design/UiToolkit 49.3절 UO2a). UE `FText::IsWhitespace`가 쓰는 ICU
// `u_isWhitespace`와 같은 집합이다(ICUText.cpp 151–154행): Unicode 공백(Zs·Zl·Zp) 가운데 줄을 묶는
// 공백(U+00A0·U+2007·U+202F)을 뺀 것과 제어 공백 U+0009–U+000D·U+001C–U+001F다. 줄 끝에 이어진
// 공백은 줄 폭 맞춤 판정에서 빠진다(UE `FBreakCandidate::TrimmedWidth` — TextLayout.cpp 623행).
//
// 사용 예:
//   const bool hangs = text::IsWhitespaceCluster(utf8, clusterBegin, clusterEnd);
namespace rocks::text {

namespace whitespace_detail {

constexpr char32_t TabFirst = 0x0009;
constexpr char32_t CarriageReturn = 0x000D;
constexpr char32_t FileSeparator = 0x001C;
constexpr char32_t UnitSeparator = 0x001F;
constexpr char32_t Space = 0x0020;
constexpr char32_t OghamSpaceMark = 0x1680;
constexpr char32_t EnQuad = 0x2000;
constexpr char32_t HairSpace = 0x200A;
constexpr char32_t FigureSpace = 0x2007;
constexpr char32_t LineSeparator = 0x2028;
constexpr char32_t ParagraphSeparator = 0x2029;
constexpr char32_t MediumMathematicalSpace = 0x205F;
constexpr char32_t IdeographicSpace = 0x3000;

} // namespace whitespace_detail

// codePoint가 ICU u_isWhitespace 공백인지다.
constexpr bool IsWhitespace(char32_t codePoint) noexcept {
    namespace ws = whitespace_detail;
    return (codePoint >= ws::TabFirst && codePoint <= ws::CarriageReturn) ||
           (codePoint >= ws::FileSeparator && codePoint <= ws::UnitSeparator) ||
           codePoint == ws::Space || codePoint == ws::OghamSpaceMark ||
           (codePoint >= ws::EnQuad && codePoint <= ws::HairSpace &&
            codePoint != ws::FigureSpace) ||
           codePoint == ws::LineSeparator || codePoint == ws::ParagraphSeparator ||
           codePoint == ws::MediumMathematicalSpace || codePoint == ws::IdeographicSpace;
}

// 검증된 UTF-8 utf8의 [begin, end)가 비지 않고 모두 공백인지다(grapheme 클러스터 하나 — 결합
// 문자가 붙은 공백은 공백이 아니다).
inline bool IsWhitespaceCluster(StringView utf8, usize begin, usize end) noexcept {
    if (begin >= end || end > utf8.ByteCount()) {
        return false;
    }

    usize offset = begin;
    while (offset < end) {
        char32_t codePoint = 0;
        const usize length = DecodeUtf8(utf8, offset, codePoint);
        if (length == 0 || !IsWhitespace(codePoint)) {
            return false;
        }

        offset += length;
    }

    return true;
}

} // namespace rocks::text
