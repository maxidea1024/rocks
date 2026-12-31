#pragma once

#include "AnimationGraphMembersModel.h"

#include <Core/Math/Vector2.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <UiCore/DragOverReply.h>
#include <UiCore/Element.h>
#include <UiFramework/Lists/TableRowSource.h>

namespace rocks::ui {

class ExpanderArrow;
class Frame;
class InlineEditableText;
class TextLabel;
struct DragEvent;

} // namespace rocks::ui

namespace rocks::editor {

class AnimationGraphMembersView;

// Members 나무의 멤버 줄이다. 펼침 화살표, 파라미터면 타입 색의 핀 그림, 제자리에서 고치는 이름이
// 있다. 툴팁은 이름과 타입, 설명이다. 파라미터 줄은 끌어 온 파라미터를 받아 순서를 바꾼다. 놓을
// 자리는 줄의 위나 아래에 선으로 보인다.
class AnimationGraphMemberRow final : public ui::Element {
    ROCKS_UI_ELEMENT(AnimationGraphMemberRow, ui::Element)

public:
    AnimationGraphMemberRow(Allocator& allocator, AnimationGraphMembersView& view) noexcept;
    ~AnimationGraphMemberRow() noexcept override;

    Result<void> Initialize() noexcept;
    Result<void> Bind(ui::TableItem item) noexcept;
    void SetSelected(bool selected) noexcept;
    // 도는 그래프면 이름을 활동의 색으로 보인다.
    void SetRunning(bool running) noexcept;

    bool IsRunning() const noexcept {
        return running_;
    }

    uint64 Key() const noexcept {
        return item_.key;
    }

    ui::InlineEditableText* Label() const noexcept {
        return label_.Get();
    }

    // 놓을 자리의 선이 보이는지다(시험). 값은 줄의 아래쪽이면 참이다.
    Optional<bool> DropLine() const noexcept {
        return dropBelow_;
    }

    Vec2 ComputeDesiredSize(float scale) const noexcept override;
    Result<void> Arrange(const ui::Geometry& geometry) noexcept override;
    Result<void> OnPaint(ui::PaintList& list, int32 layer) const noexcept override;
    Result<void> OnPaintOverlay(ui::PaintList& list, int32 layer) const noexcept override;
    void OnMouseEnter(uint32 user) noexcept override;
    void OnMouseLeave(uint32 user) noexcept override;
    ui::DragOverReply OnDragOver(const ui::DragEvent& event) noexcept override;
    void OnDragLeave(const ui::DragEvent& event) noexcept override;
    bool OnDrop(const ui::DragEvent& event) noexcept override;

private:
    Result<void> BindToolTip(const AnimationGraphMember& member) noexcept;
    void ShowUnnamed() noexcept;
    // 포인터가 줄의 아래 절반에 있는지다.
    bool IsBelow(const ui::DragEvent& event) const noexcept;
    void SetDropLine(Optional<bool> below) noexcept;

    Allocator& allocator_;
    AnimationGraphMembersView& view_;
    ui::TableItem item_{};
    SharedPtr<ui::ExpanderArrow> expander_;
    // 파라미터의 것이다. 다른 멤버면 접는다.
    SharedPtr<ui::Frame> icon_;
    SharedPtr<ui::InlineEditableText> label_;
    // 이름이 빈 멤버의 글이다. 이름을 고치는 동안에는 숨긴다.
    SharedPtr<ui::TextLabel> unnamed_;
    Optional<bool> dropBelow_{};
    uint32 hoverCount_ = 0;
    bool selected_ = false;
    bool running_ = false;
};

} // namespace rocks::editor
