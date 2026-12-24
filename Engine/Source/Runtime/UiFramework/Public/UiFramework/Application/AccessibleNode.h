#pragma once

#include <Core/Memory/UniquePtr.h>
#include <Core/Text/String.h>
#include <UiCore/Element.h>
#include <Core/Memory/SharedPtr.h>

namespace rocks::ui {

class Element;
// 플랫폼 접근성 어댑터가 UI 스레드에서 만든 스냅샷이다. 문자열과 창 좌표는 다음 프레임에도
// 유효하며 native는 접근성 동작을 전달할 때만 잠그는 약한 참조다.
struct AccessibleNode {
    explicit AccessibleNode(Allocator& allocator) noexcept
        : name(allocator), summary(allocator), value(allocator) {
    }

    String name;
    String summary;
    // 요소 전체의 창 좌표다(잘리지 않은 자리).
    Box2<float> bounds{};
    // 그 가운데 조상 clip이 남긴 부분이다. offscreen이면 뜻이 없다.
    Box2<float> visibleBounds{};
    // 스크롤이나 clip에 모두 가려 보이지 않는지다(넓이가 없는 요소 포함). 창 밖인지는 보지 않는다.
    bool offscreen = false;
    WeakPtr<Element> native;
    usize parent = IndexNone;
    // 진단 도구에 보일 형식 이름이다(ROCKS_UI_ELEMENT의 이름 — 프로그램이 끝날 때까지 산다).
    StringView className{};
    AccessibleRole role = AccessibleRole::Group;
    AccessibleState state{};
    AccessibleValue value;
    // 이 노드에 부탁할 수 있는 동작이다(Application::PerformAccessibleAction). 요소 자신의 것과
    // 묶음이 대신 하는 것(목록 행 고르기 등)을 합쳤다.
    AccessibleActions actions{};
    bool enabled = true;
    bool focusable = false;
    bool focused = false;
    // 글자·단어·줄 단위로 읽을 글이다. 초점이 있는 편집 칸에만 있다. 없으면 null이다.
    UniquePtr<AccessibleTextContent> document{};
};
} // namespace rocks::ui
