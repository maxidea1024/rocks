#pragma once

#include <Core/Math/Rect.h>
#include <PlatformWindow/Accessibility/AccessibilityNode.h>
#include <UiCore/Accessibility/AccessibleAction.h>
#include <UiFramework/Application/AccessibleNode.h>

namespace rocks::ui {

// UI 접근성 노드를 플랫폼 노드로 옮긴다(WindowAccessibility만 쓴다 — Docs/Design/UiToolkit
// 53.14.5절). 두 모듈이 서로를 모르므로 이름이 같은 형식이 둘씩 있다.

ROCKS_UIWINDOWHOST_API platform::AccessibilityRole
ToAccessibilityRole(AccessibleRole role) noexcept;
ROCKS_UIWINDOWHOST_API AccessibleAction
ToAccessibleAction(platform::AccessibilityAction action) noexcept;

// 글을 플랫폼 형식으로 옮긴다. 큰 배열은 source에서 가져온다. 실패는 할당 실패뿐이다.
ROCKS_UIWINDOWHOST_API Result<UniquePtr<platform::AccessibilityText>>
ToAccessibilityText(Allocator& allocator, AccessibleTextContent&& source) noexcept;

// source의 문자열을 가져와 node를 채운다. 번호와 초점과 글은 부르는 쪽이 정한다. client는 창
// 영역(물리 픽셀)이고 사각형을 여기에 자른다.
ROCKS_UIWINDOWHOST_API void FillAccessibilityNode(AccessibleNode&& source,
                                                  const Box2<float>& client,
                                                  platform::AccessibilityNode& node) noexcept;

} // namespace rocks::ui
