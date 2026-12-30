#pragma once

#include "AnimationTimelineRow.h"

#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <UiCore/Element.h>

namespace rocks::ui {

class Button;
class ComboButton;
class Frame;
class InlineEditableText;
class TextLabel;
class TextShaper;
enum class TextCommitReason : uint8;

} // namespace rocks::ui

namespace rocks::editor {

class AnimationTimelineRowList;

// 타임라인의 왼쪽에 있는 줄 하나다(Docs/Design/AnimationComposition 13.14.5절). 접는 화살표, 까닭이
// 있는 아이콘, 이름, 메뉴 단추가 차례로 있다. 메뉴 단추는 포인터가 줄 위에 있거나 그 메뉴가 열려
// 있는 동안에만 보인다. 고칠 수 있는 이름을 두 번 누르면 칸이 된다(13.16.6절).
// AnimationTimelineRowList가 만들고, 넘길 때 다른 줄로 다시 묶는다.
class AnimationTimelineRowCell final : public ui::Element {
    ROCKS_UI_ELEMENT(AnimationTimelineRowCell, ui::Element)

public:
    AnimationTimelineRowCell(Allocator& allocator, AnimationTimelineRowList& list,
                             SharedPtr<ui::TextShaper> shaper) noexcept;
    ~AnimationTimelineRowCell() noexcept override;

    // 한 번만 부른다(AlreadyExists). 오류: 할당 실패, 요소 만들기의 오류.
    Result<void> Initialize() noexcept;
    // lane의 줄을 보인다. 다른 줄로 바뀌면 열린 메뉴를 닫는다. 이름을 고치는 중이면 같은 번호의
    // 줄일 때만 친 글이 남는다. 오류: 글자의 오류. 이때 앞의 글이 남을 수 있다.
    Result<void> Bind(usize lane, AnimationTimelineRow&& row) noexcept;
    // 이름의 칸을 연다. 고칠 수 없는 줄이거나 포인터를 쥔 요소가 있으면 아무 일도 하지 않는다.
    void StartRename(uint32 user) noexcept;
    // 쓰지 않고 칸을 닫는다.
    void CancelRename() noexcept;
    bool IsRenaming() const noexcept;
    // 열린 메뉴와 칸을 닫고 목록을 놓는다. 요소가 목록보다 오래 살아도 목록을 부르지 않는다.
    void Detach() noexcept;

    usize Lane() const noexcept {
        return lane_;
    }

    // Bind를 부른 적이 있는지다.
    bool IsBound() const noexcept {
        return isBound_;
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

    // 고칠 수 있는 줄에 묶인 적이 없으면 null이다.
    ui::InlineEditableText* NameEditor() const noexcept {
        return nameEditor_.Get();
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
    Result<void> MakeNameEditor() noexcept;
    Result<void> BindName() noexcept;
    Result<void> BindArrow() noexcept;
    Result<void> BindIcon() noexcept;
    void ShowMenuButton() noexcept;
    bool CheckName(StringView text, Text& error) const noexcept;
    void OnNameCommitted(StringView text, ui::TextCommitReason reason) noexcept;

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
    // 고칠 수 없는 이름이다. 번역되는 글이라 칸의 글과 따로 둔다.
    SharedPtr<ui::TextLabel> name_;
    // 고칠 수 있는 이름이다. 처음 필요할 때 만든다.
    SharedPtr<ui::InlineEditableText> nameEditor_;
    SharedPtr<ui::ComboButton> menu_;
    SharedPtr<ui::TextLabel> menuLabel_;
};

} // namespace rocks::editor
