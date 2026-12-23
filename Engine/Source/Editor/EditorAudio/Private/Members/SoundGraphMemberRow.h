#pragma once

#include <Core/Memory/SharedPtr.h>
#include <UiCore/Element.h>
#include <UiFramework/Lists/TableRowSource.h>

namespace rocks::ui {

class ExpanderArrow;
class Frame;
class InlineEditableText;
class TextLabel;

} // namespace rocks::ui

namespace rocks::editor {

class SoundGraphMembersView;

// Members 트리의 멤버 줄이다: 값 타입 색의 핀 그림과 제자리에서 고치는 이름. 툴팁은 타입과 노드
// 수다.
class SoundGraphMemberRow final : public ui::Element {
    ROCKS_UI_ELEMENT(SoundGraphMemberRow, ui::Element)

public:
    SoundGraphMemberRow(Allocator& allocator, SoundGraphMembersView& view) noexcept;
    ~SoundGraphMemberRow() noexcept override;

    Result<void> Initialize() noexcept;
    Result<void> Bind(ui::TableItem item) noexcept;
    void SetSelected(bool selected) noexcept;

    uint64 Key() const noexcept {
        return item_.key;
    }

    ui::InlineEditableText* Label() const noexcept {
        return label_.Get();
    }

    Vec2 ComputeDesiredSize(float scale) const noexcept override;
    Result<void> Arrange(const ui::Geometry& geometry) noexcept override;
    Result<void> OnPaint(ui::PaintList& list, int32 layer) const noexcept override;
    void OnMouseEnter(uint32 user) noexcept override;
    void OnMouseLeave(uint32 user) noexcept override;

private:
    void ShowUnnamed() noexcept;

    Allocator& allocator_;
    SoundGraphMembersView& view_;
    ui::TableItem item_{};
    SharedPtr<ui::ExpanderArrow> expander_;
    SharedPtr<ui::Frame> icon_;
    SharedPtr<ui::InlineEditableText> label_;
    // 이름이 빈 멤버의 글이다. 이름을 고치는 동안은 숨긴다.
    SharedPtr<ui::TextLabel> unnamed_;
    uint32 hoverCount_ = 0;
    bool selected_ = false;
};

} // namespace rocks::editor
