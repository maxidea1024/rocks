#pragma once

#include "AccessibleClip.h"

#include <Core/Containers/Array.h>
#include <UiFramework/Application/AccessibleNode.h>

namespace rocks::ui {

// 요소 트리에서 접근성 노드를 만든다(Application::AccessibleTree만 쓴다). 배치용 틀을 빼고 이름을
// 정하는 규칙은 Docs/Design/UiToolkit 53.14.3절 "트리 다듬기"다.
class AccessibleTreeBuilder {
public:
    // focus는 살펴보는 사용자의 초점 요소다(없으면 null).
    AccessibleTreeBuilder(Allocator& allocator, const Element* focus) noexcept;

    // root부터 전위 순서로 노드를 만든다. 할당 실패나 잘못된 배치 사각형이면 그 오류다.
    Result<void> Build(const SharedPtr<Element>& root) noexcept;
    Array<AccessibleNode>& Nodes() noexcept;

private:
    // 아직 보지 않은 요소와 위에서 정해져 내려온 것이다.
    struct Pending {
        SharedPtr<Element> element;
        // 가장 가까운 남은 조상의 노드 자리다.
        usize parent = IndexNone;
        bool enabled = true;
        // 포인터 입력을 받지 않는 조상(HitTestInvisible)이 없다.
        bool interactive = true;
        // 이름에 자식 글자를 이미 담은 조상 아래다(버튼 안 글자를 따로 내지 않는다).
        bool named = false;
        // 안쪽 편집 칸에 이름을 물려줄 틀이다(EditableTextBox·SpinBox 등). 없으면 null이다.
        const Element* frame = nullptr;
        // 이 요소가 들어온 조상 clip이다.
        AccessibleClip clip{};
    };

    Result<void> Visit(const Pending& current) noexcept;
    // 이름과 설명을 채운다.
    Result<void> Describe(const Element& element, const Element* frame,
                          AccessibleNode& node) const noexcept;
    // 초점이 있는 요소의 글을 채운다(글이 없는 요소면 그대로 둔다).
    Result<void> ReadText(const Element& element, AccessibleNode& node) const noexcept;
    Result<void> PushChildren(const Element& element, const Pending& inherited) noexcept;

    Allocator& allocator_;
    const Element* focus_;
    Array<Pending> pending_;
    Array<AccessibleNode> nodes_;
};

} // namespace rocks::ui
