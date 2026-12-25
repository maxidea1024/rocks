#pragma once

#include <Core/Optional.h>
#include <UiCore/Styles/HeaderRowStyle.h>
#include <UiFramework/Controls/Button.h>
#include <UiFramework/Lists/ColumnSortMode.h>

namespace rocks::ui {

class HorizontalStack;
class Image;
class TextLabel;

// 열 머리 칸 하나다(UE STableColumnHeader — 26.5절). 머리 글자와 그 오른쪽 정렬 화살표(정렬 중일
// 때만)를 칸 높이 가운데에 두고, 누르면 정렬 요청이다(HeaderRow가 onClicked를 묶는다). 고정·수동
// 폭 열은 원하는 폭을 그 폭으로 돌려준다(분할 막대의 내용 크기 칸).
class HeaderColumnCell final : public Button {
    ROCKS_UI_ELEMENT(HeaderColumnCell, Button)

public:
    explicit HeaderColumnCell(Allocator& allocator) noexcept;

    // content는 머리 글자나 머리 칸 요소(HeaderColumnArgs::content)이고 비어 있을 수 있다(머리 글자
    // 없는 열). 열이 content보다 좁으면 content의 폭을 줄인다(정렬 화살표는 그대로 보인다).
    Result<void> Initialize(const SharedPtr<Element>& content, StackAlignment align) noexcept;
    void ApplyHeaderStyle(const HeaderRowStyle& style) noexcept;
    void SetSortMode(ColumnSortMode mode) noexcept;
    void SetFixedWidth(Optional<float> width) noexcept;
    // 수동으로 정한 폭과 별개로 글자·정렬 화살표·여백이 차지하는 폭이다.
    float ContentWidth() const noexcept;
    Vec2 ComputeDesiredSize(float scale) const noexcept override;

private:
    void RefreshSortIcon() noexcept;

    Allocator& allocator_;
    SharedPtr<HorizontalStack> row_;
    SharedPtr<Image> sortIcon_;
    HeaderRowStyle headerStyle_;
    ColumnSortMode sortMode_ = ColumnSortMode::None;
    Optional<float> width_{};
};

} // namespace rocks::ui
