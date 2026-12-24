#pragma once

#include <Core/Containers/Array.h>
#include <UiCore/Accessibility/AccessibleTextCharacter.h>
#include <UiCore/Accessibility/AccessibleTextLine.h>

namespace rocks::ui {

// 판독기가 글자·단어·줄 단위로 읽을 편집 칸의 글이다(Element::GetAccessibleTextContent —
// Docs/Design/UiToolkit 53.14.6절). 위치는 모두 UTF-16이다. 직접 채우지 말고 UiFramework의
// AccessibleTextWriter로 만든다.
struct AccessibleTextContent {
    explicit AccessibleTextContent(Allocator& allocator) noexcept
        : text(allocator), characters(allocator), words(allocator), lines(allocator) {
    }

    Array<char16_t> text;
    // 고른 쪽의 고정된 끝과 움직이는 끝(caret)이다. 같으면 고른 글이 없다.
    uint32 anchor = 0;
    uint32 caret = 0;
    // 문서의 보이는 줄만 줄 때 첫 줄의 문서 줄 번호다. 글 전체면 0이다.
    uint32 firstLine = 0;
    // 문서 안의 anchor·caret 자리를 나타내는 값이다. 보이는 줄만 줄 때 채운다. 선택이 보이는 줄
    // 밖에 있어도, 스크롤만 한 것과 선택을 옮긴 것이 갈린다.
    uint64 selectionVersion = 0;
    Array<AccessibleTextCharacter> characters;
    // 단어의 시작 위치다. 단어 뒤의 공백은 그 단어에 들고, 줄바꿈 글자는 따로 한 단어다.
    Array<uint32> words;
    Array<AccessibleTextLine> lines;
};

} // namespace rocks::ui
