#pragma once

#include "AccessibilityChange.h"

#include <Core/Containers/Array.h>
#include <Core/Result.h>
#include <PlatformWindow/Accessibility/AccessibilitySnapshot.h>

namespace rocks::platform {

// before에서 after로 바뀐 것을 알릴 순서대로 changes 뒤에 붙인다(Docs/Design/UiToolkit 53.14.5절).
// before가 null이면 첫 발행이다: 창 노드의 구조 변화와 초점만 붙인다. 새로 생긴 노드의 속성은 따로
// 알리지 않는다(구조 변화를 받은 도구가 읽는다). OS 호출이 없는 값 비교라 모든 플랫폼에서
// 시험한다(시험이 부르므로 export한다).
// 실패: OutOfMemory다. changes에는 일부만 있을 수 있으므로 호출자가 쓰지 않는다.
//
// 사용 예:
//   Array<AccessibilityChange> changes(allocator);
//   if (CollectAccessibilityChanges(previous, *next, changes)) { ... 하나씩 OS 이벤트로 ... }
ROCKS_PLATFORMWINDOW_API Result<void>
CollectAccessibilityChanges(const AccessibilitySnapshot* before, const AccessibilitySnapshot& after,
                            Array<AccessibilityChange>& changes) noexcept;

} // namespace rocks::platform
