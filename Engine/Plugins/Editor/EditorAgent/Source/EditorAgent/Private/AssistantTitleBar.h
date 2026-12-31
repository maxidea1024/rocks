#pragma once

#include "AssistantParts.h"

#include <Core/Memory/SharedPtr.h>
#include <UiCore/Element.h>

namespace rocks::ui {

class Frame;
class InlineEditableText;

} // namespace rocks::ui

namespace rocks::editor {

// 대화 칸의 제목 줄이다: 옆줄 단추, 대화의 제목, 오른쪽 끝의 것들, 전체 폭의 아래 선.
//
// 제목은 옆줄이 접히면 줄 전체의 가운데이고 펼치면 왼쪽이다. 오른쪽 끝의 것이 생겨도 가운데는
// 그대로다. 길면 양쪽의 단추를 피해 옮기고, 그래도 넘치면 말줄임한다. 고치는 동안에는 남는 폭을 다
// 쓴다.
class AssistantTitleBar final : public ui::Element {
    ROCKS_UI_ELEMENT(AssistantTitleBar, Element)

public:
    explicit AssistantTitleBar(Allocator& allocator) noexcept : Element(allocator) {
    }

    // 한 번만 부른다. end는 없어도 된다.
    Result<void> Build(AssistantParts& parts, const SharedPtr<ui::Element>& toggle,
                       const SharedPtr<ui::InlineEditableText>& title,
                       const SharedPtr<ui::Element>& end) noexcept;
    void SetCentered(bool centered) noexcept;
    // 바탕을 지금 모양에 맞춘다(AssistantParts::IsGlass).
    void ApplyLook(AssistantParts& parts) noexcept;

    Vec2 ComputeDesiredSize(float scale) const noexcept override;
    Result<void> Arrange(const ui::Geometry& geometry) noexcept override;

private:
    SharedPtr<ui::Frame> ground_;
    SharedPtr<ui::Element> toggle_;
    SharedPtr<ui::InlineEditableText> title_;
    SharedPtr<ui::Element> end_;
    SharedPtr<ui::Element> line_;
    bool centered_ = true;
};

} // namespace rocks::editor
