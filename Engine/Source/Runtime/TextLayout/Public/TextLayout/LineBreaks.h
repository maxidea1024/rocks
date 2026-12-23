#pragma once

#include <TextLayout/TextBackend.h>

namespace rocks::text {

// 한글 줄바꿈 방식이다(UE EHangulTextWrappingMethod — Docs/Design/UiToolkit 20장).
enum class HangulWrapping : uint8 {
    // 음절 사이마다 나눌 수 있다(ICU 줄 규칙 그대로 — UAX #14 LB31).
    Syllable,
    // 이어진 한글 음절 사이에서는 나누지 않는다(UE 기본). 공백 뒤, 한글과 다른 글자 사이의 경계와
    // 금칙은 ICU 그대로다.
    Word
};

// utf8에서 줄을 나눌 수 있는 byte 위치를 out에 쓴다(0은 빼고 끝은 넣는다, 오름차순). ICU 줄
// 경계(TextBackend::FindBoundaries Line)에서 hangul이 Word면 앞뒤가 모두 완성형 한글 음절
// (U+AC00–U+D7A3)인 자리를 뺀다. 자모(U+1100–U+11FF 등)는 UE처럼 보지 않는다. culture는 줄 규칙
// 로캘이다(예 "ko", 비면 root).
//
// 사용 예:
//   Array<usize> breaks(allocator);
//   auto found = text::FindLineBreaks(backend, "한국어 줄바꿈", "ko", HangulWrapping::Word,
//   breaks);
//   // breaks = {10, 19}: "한국어 " | "줄바꿈"
//
// 오류: 잘못된 UTF-8·너무 긴 culture는 InvalidArgument, 할당 실패는 OutOfMemory다.
ROCKS_TEXTLAYOUT_API Result<void> FindLineBreaks(TextBackend& backend, StringView utf8,
                                                 StringView culture, HangulWrapping hangul,
                                                 Array<usize>& out) noexcept;

} // namespace rocks::text
