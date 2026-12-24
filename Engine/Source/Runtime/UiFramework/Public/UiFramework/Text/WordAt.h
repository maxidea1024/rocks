#pragma once

#include <Core/Containers/Span.h>
#include <Core/Text/StringView.h>

namespace rocks::ui {

// 단어 경계(breaks — TextShaper::FindWordBoundaries 모양: 오름차순 구간 끝 byte, 마지막은 글 끝)로
// offset의 단어 [begin, end)를 구한다(UE FTextLayout::GetWordAt — TextLayout.cpp 2524–2569행).
// offset 뒤 경계(끝이면 끝)부터 거꾸로 가며 공백이 아닌 글자가 있는 첫 구간을 고른다 — 단어 뒤
// 공백을 눌러도 앞 단어다. 편집 텍스트·코드 편집기·리치 텍스트 선택이 같이 쓴다. 못 찾으면
// 거짓이다.
//
// 사용 예:
//   Array<usize> breaks(allocator);
//   if (shaper.FindWordBoundaries(text, breaks) && FindWordAt(text, breaks.View(), at, begin, end))
//       Select(begin, end);
ROCKS_UIFRAMEWORK_API bool FindWordAt(StringView text, Span<const usize> breaks, usize offset,
                                      usize& begin, usize& end) noexcept;

} // namespace rocks::ui
