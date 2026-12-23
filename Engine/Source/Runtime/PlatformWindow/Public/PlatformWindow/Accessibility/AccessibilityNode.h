#pragma once

#include <Core/Math/Rect.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>
#include <PlatformWindow/Accessibility/AccessibilityActions.h>
#include <PlatformWindow/Accessibility/AccessibilityExpansion.h>
#include <PlatformWindow/Accessibility/AccessibilityRole.h>
#include <PlatformWindow/Accessibility/AccessibilitySelectionMode.h>
#include <PlatformWindow/Accessibility/AccessibilityText.h>
#include <PlatformWindow/Accessibility/AccessibilityToggle.h>
#include <PlatformWindow/Accessibility/AccessibilityValueKind.h>

namespace rocks::platform {

// 접근성 트리의 노드 하나다(Docs/Design/UiToolkit 53.14.4절). 만드는 쪽은 위쪽 필드를 채워
// AccessibilitySnapshot::TryAdd에 넘기고, 트리 자리(parent부터 previous까지)는 스냅샷이 채운다.
struct AccessibilityNode {
    explicit AccessibilityNode(Allocator& allocator) noexcept
        : name(allocator), description(allocator), text(allocator) {
    }

    // 창 안에서 노드를 가리키는 번호다. 창 노드는 1이고 0은 없는 번호다. 같은 요소는 다음
    // 스냅샷에서도 같은 번호여야 하고, 사라진 요소의 번호를 다른 요소에 다시 주지 않는다.
    uint32 id = 0;
    AccessibilityRole role = AccessibilityRole::Group;
    // 판독기가 읽는 이름이다(UTF-8).
    String name;
    // 덧붙는 설명이다(툴팁 등). 없으면 비운다.
    String description;
    // 진단 도구에 보이는 형식 이름이다. 프로그램이 끝날 때까지 살아 있는 문자열만 넣는다(복사하지
    // 않는다).
    StringView className{};
    // 창 client 물리 픽셀이다. 조상이 자른 만큼 잘라 넣는다.
    IntRect bounds{};
    bool enabled = true;
    bool focusable = false;
    // 키보드 초점이 이 노드에 있는지다. 스냅샷에 하나 이하다.
    bool focused = false;
    // 스크롤되거나 잘려 보이지 않는지다.
    bool offscreen = false;
    AccessibilityToggle toggle = AccessibilityToggle::None;
    AccessibilityExpansion expansion = AccessibilityExpansion::None;
    // 자손 항목을 고르는 방식이다(목록·탭 줄만).
    AccessibilitySelectionMode selectionMode = AccessibilitySelectionMode::None;
    // 그 선택이 바뀔 때마다 다른 값이다(보이는 항목만 노드가 있는 목록). 앞 발행과 다르면, 앞에
    // 없던 항목이 골라진 채 나타난 것도 선택이 바뀐 것으로 알린다. 모든 항목이 늘 노드로 있으면 0.
    uint32 selectionVersion = 0;
    // 고를 수 있는 항목인지와 골랐는지다.
    bool selectable = false;
    bool selected = false;
    // 트리 항목의 깊이(1부터)와 형제 가운데 순서(1부터)·개수다. 모르면 0이다. 화면 밖이라 노드가
    // 없는 항목도 센다.
    uint32 level = 0;
    uint32 position = 0;
    uint32 setSize = 0;
    AccessibilityValueKind valueKind = AccessibilityValueKind::None;
    // 값을 도구가 바꿀 수 없는지다.
    bool readOnly = false;
    // 비밀번호 칸이다. text는 비워 둔다(스냅샷이 거부한다).
    bool password = false;
    String text;
    double number = 0.0;
    double minimum = 0.0;
    double maximum = 0.0;
    // 키보드로 한 번 움직이는 양이다. 모르면 0이다.
    double step = 0.0;
    AccessibilityActions actions{};
    // 글자·단어·줄 단위로 읽을 글이다. 초점이 있는 편집 칸에만 붙인다. 없으면 null이다. 비밀번호
    // 칸에는 붙이지 않는다(스냅샷이 거부한다).
    UniquePtr<AccessibilityText> document{};

    // 스냅샷이 채우는 트리 자리다(노드 배열의 번째). 없으면 IndexNone이다.
    usize parent = IndexNone;
    usize firstChild = IndexNone;
    usize lastChild = IndexNone;
    usize next = IndexNone;
    usize previous = IndexNone;
};

} // namespace rocks::platform
