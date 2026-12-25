#pragma once

#include "AccessibilityTextRange.h"

#include <Core/Containers/Span.h>
#include <Core/Math/Rect.h>
#include <Core/Math/Vector2.h>
#include <Core/Optional.h>
#include <PlatformWindow/Accessibility/AccessibilityTextCharacter.h>
#include <PlatformWindow/Accessibility/AccessibilityTextLine.h>
#include <PlatformWindow/Accessibility/AccessibilityTextUnit.h>

namespace rocks::platform {

struct AccessibilityText;

// 편집 칸의 글을 읽는 계산이다(Docs/Design/UiToolkit 53.14.6절). OS backend의 글 범위가 쓴다.
// 배열을 가리키기만 하고 할당하지 않아 어느 스레드에서나 쓸 수 있다. 배열은
// AccessibilityText::IsValid의 규칙에 맞아야 하고 이 값보다 오래 살아야 한다. 받는 위치는 모두 글
// 안(0–Length)이어야 한다.
//
// 사용 예:
//   const AccessibilityTextView view = AccessibilityTextView::Of(text);
//   AccessibilityTextRange line = view.Expand(AccessibilityTextUnit::Line, caret);
//   int32 moved = 0;
//   const uint32 next = view.MoveOffset(AccessibilityTextUnit::Word, caret, 1, moved);
struct ROCKS_PLATFORMWINDOW_API AccessibilityTextView {
    static AccessibilityTextView Of(const AccessibilityText& text) noexcept;

    uint32 Length() const noexcept;
    // offset이 든 단위의 시작이다. 글의 끝은 글자 단위로는 그 자리, 다른 단위로는 마지막 것이다.
    uint32 StartOf(AccessibilityTextUnit unit, uint32 offset) const noexcept;
    // offset 뒤(앞)의 첫 단위 시작이다. 없으면 비어 있다.
    Optional<uint32> NextStart(AccessibilityTextUnit unit, uint32 offset) const noexcept;
    Optional<uint32> PreviousStart(AccessibilityTextUnit unit, uint32 offset) const noexcept;
    // offset이 든 단위 전체다.
    AccessibilityTextRange Expand(AccessibilityTextUnit unit, uint32 offset) const noexcept;

    // 위치를 단위의 경계로 count번 옮긴다(음수면 앞으로). 마지막 경계는 글의 끝이다. 옮긴 횟수를
    // moved에 쓴다(방향의 부호가 붙는다).
    uint32 MoveOffset(AccessibilityTextUnit unit, uint32 offset, int32 count,
                      int32& moved) const noexcept;
    // 범위를 단위 count개만큼 옮긴다. 비어 있던 범위는 비어 있고, 아니면 옮긴 자리의 단위 전체가
    // 된다. 한 번도 옮기지 못하면 그대로다.
    AccessibilityTextRange MoveRange(AccessibilityTextUnit unit, AccessibilityTextRange range,
                                     int32 count, int32& moved) const noexcept;

    // offset이 든 화면 줄의 번째다.
    usize LineIndex(uint32 offset) const noexcept;
    // line번째 줄에서 range가 차지하는 상자다(client 픽셀). 그 줄에 글자가 없으면 비어 있다.
    Optional<Box2<float>> LineBox(usize line, AccessibilityTextRange range) const noexcept;
    // client 점에서 가장 가까운 글자의 시작이다. 마지막 줄의 오른쪽 빈 곳은 글의 끝이다.
    uint32 OffsetAt(Vec2 point) const noexcept;

    Span<const char16_t> text{};
    Span<const AccessibilityTextCharacter> characters{};
    Span<const uint32> words{};
    Span<const AccessibilityTextLine> lines{};
    // 글이 문서의 일부면 첫 줄의 문서 줄 번호다(AccessibilityText::firstLine).
    uint32 firstLine = 0;

    // line번째 줄의 끝(다음 줄의 시작)이다.
    uint32 LineEnd(usize line) const noexcept;

private:
    // offset이 줄바꿈 바로 뒤인지다.
    bool IsAfterBreak(uint32 offset) const noexcept;
};

// 두 글의 위치를 문서 순서로 비교한다: 앞이면 음수, 같으면 0, 뒤면 양수다. 첫 줄이 다르면 문서 줄
// 번호와 줄 안의 자리로 비교한다.
ROCKS_PLATFORMWINDOW_API int32 CompareTextOffsets(const AccessibilityTextView& left,
                                                  uint32 leftOffset,
                                                  const AccessibilityTextView& right,
                                                  uint32 rightOffset) noexcept;

// from의 위치 offset과 같은 문서 자리를 to에서 찾는다. 첫 줄이 다르면(두 발행 사이에 스크롤됨)
// 문서 줄 번호와 줄 안의 자리로 옮기고, to가 담지 않은 줄이면 처음이나 끝으로 맞춘다.
ROCKS_PLATFORMWINDOW_API uint32 ConvertTextOffset(const AccessibilityTextView& from, uint32 offset,
                                                  const AccessibilityTextView& to) noexcept;

} // namespace rocks::platform
