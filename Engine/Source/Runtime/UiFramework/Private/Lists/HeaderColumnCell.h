#pragma once

#include <Core/Optional.h>
#include <UiCore/Styles/HeaderRowStyle.h>
#include <UiFramework/Controls/Button.h>
#include <UiFramework/Lists/ColumnSortMode.h>
#include <UiFramework/Lists/ColumnSortPriority.h>
#include <UiFramework/Popups/MenuAnchor.h>

namespace rocks::ui {

class HorizontalStack;
class Image;
class TextLabel;

// 열 머리 칸 하나다(UE STableColumnHeader — 26.5절). 머리 글자와 그 오른쪽 정렬 화살표(정렬 중일
// 때만)를 칸 높이 가운데에 두고, 누르면 정렬 요청이다(HeaderRow가 onClicked를 묶는다). 고정·수동
// 폭 열은 원하는 폭을 그 폭으로 돌려준다(분할 막대의 내용 크기 칸). 메뉴를 주면 오른쪽 끝에 메뉴
// 단추를 두고, 칸에 마우스가 있거나 메뉴가 열려 있을 때만 보인다(UE
// EHeaderComboVisibility::OnHover).
class HeaderColumnCell final : public Button {
    ROCKS_UI_ELEMENT(HeaderColumnCell, Button)

public:
    explicit HeaderColumnCell(Allocator& allocator) noexcept;

    // content는 머리 글자나 머리 칸 요소(HeaderColumnArgs::content)이고 비어 있을 수 있다(머리 글자
    // 없는 열). 열이 content보다 좁으면 content의 폭을 줄인다(정렬 화살표는 그대로 보인다).
    Result<void> Initialize(const SharedPtr<Element>& content, StackAlignment align) noexcept;
    void ApplyHeaderStyle(const HeaderRowStyle& style) noexcept;
    void SetSortMode(ColumnSortMode mode) noexcept;
    // 보조 정렬이면 화살표를 겹으로 그린다.
    void SetSortPriority(ColumnSortPriority priority) noexcept;
    // 머리를 눌러 정렬할 수 있는 열인지다(기본 참 — 아니면 올려도 바탕이 그대로다).
    void SetSortable(bool sortable) noexcept;
    // 사용자가 이 머리를 눌러 정렬했다. 그전에는 정렬 화살표를 보이지 않는다(UE
    // bHasBeenManuallySorted).
    void MarkSortedByUser() noexcept;
    void SetFixedWidth(Optional<float> width) noexcept;
    // 머리의 메뉴를 정한다. 묶이지 않은 함수면 단추를 없앤다. 오류: 할당 실패(그대로다).
    Result<void> SetMenu(MenuAnchor::MenuFactory&& makeMenu) noexcept;
    // 메뉴 단추다. 메뉴가 없으면 null이다.
    MenuAnchor* MenuButton() const noexcept;
    // 수동으로 정한 폭과 별개로 글자·정렬 화살표·여백이 차지하는 폭이다.
    float ContentWidth() const noexcept;
    Vec2 ComputeDesiredSize(float scale) const noexcept override;
    void OnMouseEnter(uint32 user) noexcept override;
    void OnMouseLeave(uint32 user) noexcept override;

private:
    Result<void> AddMenuButton() noexcept;
    void RemoveMenuButton() noexcept;
    void RefreshMenuButton() noexcept;
    void RefreshSortIcon() noexcept;

    Allocator& allocator_;
    SharedPtr<HorizontalStack> row_;
    SharedPtr<Image> sortIcon_;
    SharedPtr<Element> content_;
    SharedPtr<MenuAnchor> menu_;
    StackAlignment align_ = StackAlignment::Start;
    HeaderRowStyle headerStyle_;
    ColumnSortMode sortMode_ = ColumnSortMode::None;
    ColumnSortPriority sortPriority_ = ColumnSortPriority::Primary;
    bool sortable_ = true;
    bool sortedByUser_ = false;
    Optional<float> width_{};
};

} // namespace rocks::ui
