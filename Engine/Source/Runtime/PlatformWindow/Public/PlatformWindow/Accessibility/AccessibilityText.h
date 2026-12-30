#pragma once

#include <Core/Containers/Array.h>
#include <PlatformWindow/Accessibility/AccessibilityTextCharacter.h>
#include <PlatformWindow/Accessibility/AccessibilityTextLine.h>

namespace rocks::platform {

// 편집 칸의 글이다(Docs/Design/UiToolkit 53.14.6절). 판독기가 글자·단어·줄 단위로 읽고 선택을 볼 수
// 있게 한다. 초점이 있는 노드 하나에만 붙인다(AccessibilityNode::document). 위치는 모두 글 안의
// UTF-16 위치다. 비밀번호 칸에는 붙이지 않는다.
//
// 사용 예("ab"가 한 줄):
//   auto text = UniquePtr<AccessibilityText>::TryMake(allocator, allocator);
//   AccessibilityText& content = *text.Value();
//   (void)content.text.TryAppend(Span<const char16_t>(u"ab", 2));
//   (void)content.characters.TryPushBack({.begin = 0, .left = 10, .right = 18});
//   (void)content.characters.TryPushBack({.begin = 1, .left = 18, .right = 26});
//   (void)content.words.TryPushBack(0);
//   (void)content.lines.TryPushBack({.begin = 0, .top = 4, .bottom = 20});
//   content.anchor = content.caret = 2;
//   node.document = Move(text.Value());
struct ROCKS_PLATFORMWINDOW_API AccessibilityText {
    explicit AccessibilityText(Allocator& allocator) noexcept;

    // 위치들이 규칙에 맞는지다. 글자·단어·줄은 0에서 시작해 늘기만 하고, 글자는 빈 글에서만 비어
    // 있으며, 단어와 줄은 늘 하나 이상이다. 선택은 글 안에 있고 좌표는 유한하다. 스냅샷이 확인한다.
    bool IsValid() const noexcept;

    Array<char16_t> text;
    // 고른 쪽의 고정된 끝과 움직이는 끝(caret)이다. 같으면 고른 글이 없다.
    uint32 anchor = 0;
    uint32 caret = 0;
    // 글이 큰 문서의 일부면(화면에 보이는 줄만 줄 때) 첫 줄의 문서 줄 번호다. 전체면 0이다. 0이
    // 아니면 줄마다 줄바꿈으로 끝나야 한다(서로 다른 발행의 위치를 줄 번호로 비교한다).
    uint32 firstLine = 0;
    // 문서 안의 anchor·caret 자리를 나타내는 값이다. 일부만 준 글에서 선택이 보이는 줄 밖이면
    // anchor·caret은 처음이나 끝으로 맞춰지므로, 스크롤인지 선택을 옮긴 것인지를 이 값으로 가른다.
    // 글 전체를 줄 때는 0이다.
    uint64 selectionVersion = 0;
    Array<AccessibilityTextCharacter> characters;
    // 단어의 시작 위치다. 줄바꿈 글자는 따로 한 단어다.
    Array<uint32> words;
    Array<AccessibilityTextLine> lines;
};

} // namespace rocks::platform
