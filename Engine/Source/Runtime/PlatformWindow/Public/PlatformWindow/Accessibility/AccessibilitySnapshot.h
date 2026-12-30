#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/HashMap.h>
#include <Core/Containers/Span.h>
#include <Core/Math/IntVector.h>
#include <Core/Result.h>
#include <PlatformWindow/Accessibility/AccessibilityNode.h>

namespace rocks::platform {

// 창 하나의 접근성 트리다(Docs/Design/UiToolkit 53.14.4절). UI 스레드가 만들어 Window::
// PublishAccessibility로 넘긴다. 넘긴 뒤에는 고치지 않는다. OS 스레드의 질의가 이 값만 보고
// 답하므로 UI 스레드를 기다리지 않는다.
//
// 사용 예:
//   auto made = UniquePtr<AccessibilitySnapshot>::TryMake(allocator, allocator);
//   if (!made) { return Result<void>::Failure(made.Error()); }
//   AccessibilityNode root(allocator);
//   root.id = AccessibilitySnapshot::RootId;
//   root.role = AccessibilityRole::Window;
//   auto rootIndex = made.Value()->TryAdd(Move(root), IndexNone);
//   ... 자식도 부모의 번째와 함께 TryAdd ...
//   window.PublishAccessibility(Move(made.Value()));
class ROCKS_PLATFORMWINDOW_API AccessibilitySnapshot {
public:
    // 창 노드의 번호다.
    static constexpr uint32 RootId = 1;

    explicit AccessibilitySnapshot(Allocator& allocator) noexcept;

    // 노드를 parent(노드 번째)의 마지막 자식으로 더하고 그 번째를 돌려준다. 첫 노드만 parent가
    // IndexNone이고 번호가 RootId다. 부모를 먼저, 그 자손을 모두 더한 뒤 다음 형제를 더한다(그리는
    // 순서 — NodeAt이 나중 노드를 위에 있다고 본다).
    // 실패(더하지 않는다): 번호가 0이거나 이미 있음, 첫 노드 규칙 위반, 없는 parent, 비밀번호 칸의
    // text가 비어 있지 않음, 초점이 둘은 InvalidArgument다. 유한하지 않은 수나 거꾸로 된 범위도
    // InvalidArgument다. 글(document)이 비밀번호 칸에 있거나 규칙에 맞지 않아도
    // (AccessibilityText::IsValid) InvalidArgument다. 메모리가 모자라면 OutOfMemory다.
    Result<usize> TryAdd(AccessibilityNode&& node, usize parent) noexcept;

    // 더한 순서의 노드다. 스냅샷이 살아 있는 동안 유효하다.
    Span<const AccessibilityNode> Nodes() const noexcept;

    // 번호의 노드다. 없으면 null이다.
    const AccessibilityNode* Find(uint32 id) const noexcept;

    // 번호의 노드 번째다. 없으면 IndexNone이다.
    usize IndexOf(uint32 id) const noexcept;

    // 초점이 있는 노드의 번호다. 없으면 0이다.
    uint32 FocusedId() const noexcept;

    // client 점에 보이는 가장 위 노드의 번호다. 보이지 않는 노드는 건너뛴다. 없으면 0이다.
    uint32 NodeAt(IntVec2 point) const noexcept;

    // 항목 노드가 속한, 고르는 노드(selectionMode가 None이 아닌 가장 가까운 조상)의 번째다. 없으면
    // IndexNone이다.
    usize SelectionOwner(usize index) const noexcept;

private:
    Array<AccessibilityNode> nodes_;
    HashMap<uint32, usize> indices_;
    uint32 focused_ = 0;
};

} // namespace rocks::platform
