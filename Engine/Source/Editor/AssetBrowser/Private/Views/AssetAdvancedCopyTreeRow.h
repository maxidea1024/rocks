#pragma once

#include <Core/Memory/SharedPtr.h>
#include <UiCore/Element.h>
#include <UiFramework/Lists/TableRowSource.h>

namespace rocks::ui {

class CheckBox;
class ExpanderArrow;
class TextLabel;

} // namespace rocks::ui

namespace rocks::editor {

class AssetAdvancedCopyReport;

// Advanced Copy 보고 트리 행 높이다(트리 SetRowHeight와 행 ComputeDesiredSize가 같이 쓴다 — Asset
// Browser 폴더 트리 행과 같다).
inline constexpr float AssetAdvancedCopyRowHeight = 22.0f;

// Advanced Copy 보고 트리 행이다(Docs/Design/RocksStrata 36장 36.3절 23 — UE
// SAdvancedCopyReportDialog 행): 열 머리 자리를 따라 Asset 열(들여쓰기 + 펼침 화살표 + 고르기 칸 +
// 이름), Source 열(원본 논리 경로), Relative Destination 열(Find/Replace를 적용한 디렉터리 —
// "./Tex", 바로 아래면 ".")을 둔다. 고르기 칸은 계획 행 고름을 묶어 보이고, 누르면 보고에
// 넘긴다(Shift면 자손까지). 보고가 행보다 오래 산다.
class AssetAdvancedCopyTreeRow final : public ui::Element {
    ROCKS_UI_ELEMENT(AssetAdvancedCopyTreeRow, ui::Element)

public:
    AssetAdvancedCopyTreeRow(Allocator& allocator, AssetAdvancedCopyReport& report) noexcept;
    ~AssetAdvancedCopyTreeRow() noexcept override;

    // 부품을 만든다. 오류: 할당 실패, 두 번 부르면 AlreadyExists.
    Result<void> Initialize() noexcept;
    // item(계획 행 키)을 보인다. 오류: Initialize 전·모르는 키 NotReady, 셰이핑 오류(Warning).
    Result<void> Bind(ui::TableItem item) noexcept;
    // Relative Destination 글을 다시 푼다(Find/Replace가 바뀌면). 오류는 Bind와 같다.
    Result<void> RefreshDestination() noexcept;
    void SetSelected(bool selected) noexcept;

    uint64 Key() const noexcept {
        return item_.key;
    }

    // 지금 보이는 칸이다(시험·self-check).
    ui::CheckBox* Check() const noexcept;
    StringView NameShown() const noexcept;
    StringView SourceShown() const noexcept;
    StringView DestinationShown() const noexcept;

    Vec2 ComputeDesiredSize(float scale) const noexcept override;
    Result<void> Arrange(const ui::Geometry& geometry) noexcept override;
    Result<void> OnPaint(ui::PaintList& list, int32 layer) const noexcept override;
    void OnMouseEnter(uint32 user) noexcept override;
    void OnMouseLeave(uint32 user) noexcept override;

private:
    Allocator& allocator_;
    AssetAdvancedCopyReport& report_;
    SharedPtr<ui::ExpanderArrow> expander_;
    SharedPtr<ui::CheckBox> check_;
    SharedPtr<ui::TextLabel> name_;
    SharedPtr<ui::TextLabel> source_;
    SharedPtr<ui::TextLabel> destination_;
    ui::TableItem item_{};
    uint32 hoverCount_ = 0;
    bool selected_ = false;
    bool initialized_ = false;
};

} // namespace rocks::editor
