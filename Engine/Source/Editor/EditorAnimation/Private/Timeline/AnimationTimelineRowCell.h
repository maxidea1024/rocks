#pragma once

#include "AnimationTimelineRow.h"

#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <UiCore/Element.h>

namespace rocks::ui {

class Button;
class ComboButton;
class Frame;
class TextLabel;
class TextShaper;

} // namespace rocks::ui

namespace rocks::editor {

class AnimationTimelineRowList;

// 타임라인의 왼쪽에 있는 줄 하나다(Docs/Design/AnimationComposition 13.14.5절). 접는 화살표, 까닭이
// 있는 아이콘, 이름, 메뉴 단추가 차례로 있다. 메뉴 단추는 포인터가 줄 위에 있거나 그 메뉴가 열려
// 있는 동안에만 보인다. AnimationTimelineRowList가 만들고, 넘길 때 다른 줄로 다시 묶는다.
class AnimationTimelineRowCell final : public ui::Element {
    ROCKS_UI_ELEMENT(AnimationTimelineRowCell, ui::Element)

public:
    AnimationTimelineRowCell(Allocator& allocator, AnimationTimelineRowList& list,
                             SharedPtr<ui::TextShaper> shaper) noexcept;
    ~AnimationTimelineRowCell() noexcept override;

    // 한 번만 부른다(AlreadyExists). 오류: 할당 실패, 요소 만들기의 오류.
    Result<void> Initialize() noexcept;
    // lane의 줄을 보인다. 다른 줄로 바뀌면 열린 메뉴를 닫는다. 오류: 글자의 오류. 이때 앞의 글이
    // 남을 수 있다.
    Result<void> Bind(usize lane, AnimationTimelineRow&& row) noexcept;
    // 열린 메뉴를 닫고 목록을 놓는다. 요소가 목록보다 오래 살아도 목록을 부르지 않는다.
    void Detach() noexcept;

    usize Lane() const noexcept {
        return lane_;
    }

    const AnimationTimelineRow& Row() const noexcept {
        return row_;
    }

    // ---- 시험 ----

    ui::Button* Arrow() const noexcept {
        return arrow_.Get();
    }

    ui::ComboButton* MenuButton() const noexcept {
        return menu_.Get();
    }

    ui::TextLabel* NameLabel() const noexcept {
        return name_.Get();
    }

    Vec2 ComputeDesiredSize(float scale) const noexcept override;
    Result<void> Arrange(const ui::Geometry& geometry) noexcept override;
    Result<void> OnPaint(ui::PaintList& list, int32 layer) const noexcept override;
    ui::PointerReply OnPointerEvent(const ui::PointerEvent& event) noexcept override;
    void OnMouseEnter(uint32 user) noexcept override;
    void OnMouseLeave(uint32 user) noexcept override;

private:
    Result<void> MakeArrow() noexcept;
    Result<void> MakeMenuButton() noexcept;
    Result<void> BindArrow() noexcept;
    Result<void> BindIcon() noexcept;
    void ShowMenuButton() noexcept;

    Allocator& allocator_;
    AnimationTimelineRowList* list_ = nullptr;
    SharedPtr<ui::TextShaper> shaper_;
    usize lane_ = 0;
    AnimationTimelineRow row_{};
    bool isBound_ = false;
    bool isHovered_ = false;
    bool isMenuOpen_ = false;
    SharedPtr<ui::Button> arrow_;
    SharedPtr<ui::Frame> arrowIcon_;
    SharedPtr<ui::Frame> icon_;
    SharedPtr<ui::TextLabel> name_;
    SharedPtr<ui::ComboButton> menu_;
    SharedPtr<ui::TextLabel> menuLabel_;
};

} // namespace rocks::editor
