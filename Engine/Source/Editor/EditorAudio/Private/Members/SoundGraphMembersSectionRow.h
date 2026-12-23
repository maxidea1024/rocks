#pragma once

#include <Core/Memory/SharedPtr.h>
#include <SoundGraphTools/SoundGraphMembers.h>
#include <UiCore/Element.h>
#include <UiFramework/Lists/TableRowSource.h>

namespace rocks::ui {

class Button;
class ExpanderArrow;
class TextLabel;

} // namespace rocks::ui

namespace rocks::editor {

class SoundGraphMembersView;

// Members 트리의 구역 줄이다(Inputs·Outputs·Variables). 줄을 누르면 접고 펼치며 오른쪽 단추가 새
// 멤버를 만든다. 읽기 전용 그래프면 단추가 없다.
class SoundGraphMembersSectionRow final : public ui::Element {
    ROCKS_UI_ELEMENT(SoundGraphMembersSectionRow, ui::Element)

public:
    SoundGraphMembersSectionRow(Allocator& allocator, SoundGraphMembersView& view) noexcept;
    ~SoundGraphMembersSectionRow() noexcept override;

    Result<void> Initialize() noexcept;
    Result<void> Bind(ui::TableItem item) noexcept;

    uint64 Key() const noexcept {
        return item_.key;
    }

    soundgraph::SoundGraphMemberKind Kind() const noexcept {
        return kind_;
    }

    ui::Button* AddButton() const noexcept {
        return add_.Get();
    }

    Vec2 ComputeDesiredSize(float scale) const noexcept override;
    Result<void> Arrange(const ui::Geometry& geometry) noexcept override;
    Result<void> OnPaint(ui::PaintList& list, int32 layer) const noexcept override;
    ui::PointerReply OnPointerEvent(const ui::PointerEvent& event) noexcept override;

private:
    Allocator& allocator_;
    SoundGraphMembersView& view_;
    ui::TableItem item_{};
    soundgraph::SoundGraphMemberKind kind_ = soundgraph::SoundGraphMemberKind::Input;
    SharedPtr<ui::ExpanderArrow> expander_;
    SharedPtr<ui::TextLabel> label_;
    SharedPtr<ui::Button> add_;
};

} // namespace rocks::editor
