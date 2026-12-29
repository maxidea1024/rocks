#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>
#include <UiFramework/Text/TextLabel.h>

namespace rocks::ui {

// text에서 words의 낱말마다 맞은 구간을 앞에서부터 겹치지 않게 찾아 out에 담는다(전의 내용은
// 지운다). 대소문자는 ASCII만 접는다(TextFilterCompareText의 Partial과 같은 판정). 빈 낱말은 맞는
// 곳이 없다. 서로 다른 낱말의 구간은 겹칠 수 있다. 오류: 할당 실패 OutOfMemory.
//
// 사용 예:
//   Array<TextByteRange> ranges(allocator);
//   auto found = FindWordRanges("Left Shift", words, ranges);
ROCKS_TOOLELEMENTS_API Result<void> FindWordRanges(StringView text, Span<const String> words,
                                                   Array<TextByteRange>& out) noexcept;

// label의 글자에서 FindWordRanges의 구간을 모두 강조한다(Docs/Design/UiToolkit 35.4절 — 테마
// Highlight 색). 전의 강조는 지운다. 낱말이 없거나 맞는 곳이 없으면 강조가 없다. 글자를 다시
// 묶으면 다시 부른다. label의 소유 스레드에서 부른다. 오류: 할당 실패 OutOfMemory(전의 강조가
// 그대로다).
//
// 사용 예:
//   auto marked = HighlightWords(*name, allocator, search.Words());
ROCKS_TOOLELEMENTS_API Result<void> HighlightWords(TextLabel& label, Allocator& allocator,
                                                   Span<const String> words) noexcept;

} // namespace rocks::ui
