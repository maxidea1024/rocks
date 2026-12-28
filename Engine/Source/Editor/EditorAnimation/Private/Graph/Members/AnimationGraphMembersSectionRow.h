#pragma once

#include "AnimationGraphMembersModel.h"

#include <Core/Math/Vector2.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <UiCore/Element.h>
#include <UiFramework/Lists/TableRowSource.h>

namespace rocks::ui {

class Button;
class ExpanderArrow;
class TextLabel;

} // namespace rocks::ui

namespace rocks::editor {

class AnimationGraphMembersView;

// Members 나무의 묶음 줄이다. 줄을 누르면 접고 펼친다. Parameters와 Input Poses에는 새 멤버를
// 만드는 단추가 있다. 읽기 전용 그래프면 단추가 없다.
class AnimationGraphMembersSectionRow final : public ui::Element {
    ROCKS_UI_ELEMENT(AnimationGraphMembersSectionRow, ui::Element)

public:
    AnimationGraphMembersSectionRow(Allocator& allocator, AnimationGraphMembersView& view) noexcept;
    ~AnimationGraphMembersSectionRow() noexcept override;

    Result<void> Initialize() noexcept;
    Result<void> Bind(ui::TableItem item) noexcept;

    uint64 Key() const noexcept {
        return item_.key;
    }

    // 늘 있다. 만들 수 없는 묶음이면 접혀 있다.
    ui::Button* AddButton() const noexcept {
        return add_.Get();
    }

    Vec2 ComputeDesiredSize(float scale) const noexcept override;
    Result<void> Arrange(const ui::Geometry& geometry) noexcept override;
    Result<void> OnPaint(ui::PaintList& list, int32 layer) const noexcept override;
    ui::PointerReply OnPointerEvent(const ui::PointerEvent& event) noexcept override;

private:
    void Add() noexcept;

    Allocator& allocator_;
    AnimationGraphMembersView& view_;
    ui::TableItem item_{};
    AnimationGraphMemberKind kind_ = AnimationGraphMemberKind::Graph;
    SharedPtr<ui::ExpanderArrow> expander_;
    SharedPtr<ui::TextLabel> label_;
    SharedPtr<ui::Button> add_;
};

} // namespace rocks::editor
