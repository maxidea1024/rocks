#pragma once

#include <Core/Math/Vector4.h>
#include <Core/Memory/SharedPtr.h>
#include <Localization/Text.h>
#include <UiCore/Element.h>

namespace rocks::ui {

// 단축키 표 행 종류다(Docs/Design/UiToolkit 34.7절 "행 모양").
enum class CommandBindingRowKind : uint8 {
    // 범주 머리 띠(Header 바탕, UE Details 범주).
    Category,
    // 묶음 머리(UE Details 그룹).
    Bundle,
    // 명령 행(접근성 ListItem).
    Command,
};

// 단축키 표의 행이다(Docs/Design/UiToolkit 34.7절 — UE 디테일 행 모양). 안의 내용(범주·묶음은 머리
// 단추, 명령은 [깊이 띠][펼침 칸][이름][주 chord][보조 chord][되돌리기] 가로 줄)을 안 여백 안에
// 놓고, 바탕과 아래 1 px 구분선을 그린다. 범주는 Header 띠, 묶음·명령은 깊이별 Panel 바탕이고
// 마우스가 오르면 Header다. 높이는 PropertyGridRowMinHeight 이상이다. 명령 행은 접근성
// ListItem(이름은 명령 이름 Text라 질의 때 그 창의 언어로 풀린다), 머리 행은 Group이다.
class ROCKS_TOOLELEMENTS_API CommandBindingRow final : public Element {
    ROCKS_UI_ELEMENT(CommandBindingRow, Element)

public:
    explicit CommandBindingRow(Allocator& allocator) noexcept;

    // 한 번만 부른다(두 번째는 AlreadyExists, content가 비거나 padding이 유한·0 이상이 아니면
    // InvalidArgument). depth는 바탕색 깊이(범주 0)다.
    Result<void> Initialize(CommandBindingRowKind kind, uint32 depth, const Text& label,
                            const SharedPtr<Element>& content, Vec4 padding) noexcept;
    CommandBindingRowKind Kind() const noexcept;
    // 안 여백이다(시험 접근자 — 테마 키 "CommandBindingTable.RowPadding"·"HeaderPadding").
    Vec4 Padding() const noexcept;

    AccessibleRole GetAccessibleRole() const noexcept override;
    Text DefaultAccessibleText() const noexcept override;
    Vec2 ComputeDesiredSize(float scale) const noexcept override;
    Result<void> Arrange(const Geometry& geometry) noexcept override;
    Result<void> OnPaint(PaintList& list, int32 layer) const noexcept override;
    void OnMouseEnter(uint32 user) noexcept override;
    void OnMouseLeave(uint32 user) noexcept override;

private:
    CommandBindingRowKind kind_ = CommandBindingRowKind::Command;
    uint32 depth_ = 0;
    // 마우스가 오른 사용자 수다(여럿이 올라도 한 번만 다시 그린다).
    uint32 hoverCount_ = 0;
    Vec4 padding_{};
    Text label_;
    SharedPtr<Element> content_;
};

} // namespace rocks::ui
