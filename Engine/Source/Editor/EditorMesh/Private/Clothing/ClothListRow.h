#pragma once

#include <Base/Types.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <UiCore/Element.h>
#include <UiFramework/Lists/TableRowSource.h>

namespace rocks::ui {

class CheckBox;
class InlineEditableText;
class TextLabel;

} // namespace rocks::ui

namespace rocks::editor {

class ClothList;

// ClothList의 행이다(Docs/Design/MeshEditor 12.5절 2·3): 이름 칸 하나이거나, 열 머리가 있으면
// [켜기] [이름] [대상]이다. 칸 자리는 머리의 열을 따른다. 목록이 행을 다시 쓰므로 Bind가 값을
// 바꾼다. 소유 스레드 전용이다.
class ClothListRow final : public ui::Element {
    ROCKS_UI_ELEMENT(ClothListRow, ui::Element)

public:
    ClothListRow(Allocator& allocator, ClothList& list) noexcept;
    ~ClothListRow() noexcept override;

    // 칸을 만든다. 오류: 두 번 AlreadyExists, 할당 실패.
    Result<void> Initialize() noexcept;
    // 항목 item을 보인다. 같은 항목을 고치는 중이면 이름 칸은 그대로 둔다. 오류: Initialize 전
    // NotReady, 항목 읽기·셰이핑의 오류(Warning을 남긴다).
    Result<void> Bind(ui::TableItem item) noexcept;
    void SetSelected(bool selected) noexcept;
    // 고치던 이름을 확정하지 않고 닫는다.
    void CancelEditing() noexcept;

    const ui::TableItem& Item() const noexcept {
        return item_;
    }

    ui::InlineEditableText* Editor() const noexcept;
    // 켜기 칸과 대상 글이다(열 머리가 없는 목록이면 null).
    ui::CheckBox* Check() const noexcept;
    ui::TextLabel* Target() const noexcept;

    Vec2 ComputeDesiredSize(float scale) const noexcept override;
    Result<void> Arrange(const ui::Geometry& geometry) noexcept override;
    Result<void> OnPaint(ui::PaintList& list, int32 layer) const noexcept override;
    void OnMouseEnter(uint32 user) noexcept override;
    void OnMouseLeave(uint32 user) noexcept override;

private:
    Result<void> BuildColumns() noexcept;

    Allocator& allocator_;
    ClothList& list_;
    SharedPtr<ui::InlineEditableText> editor_;
    SharedPtr<ui::CheckBox> check_;
    SharedPtr<ui::TextLabel> target_;
    // 이름 칸에 보인 글이다(바꾸지 않은 확정을 가린다).
    String shownName_;
    ui::TableItem item_{};
    uint32 hoverCount_ = 0;
    bool selected_ = false;
};

} // namespace rocks::editor
