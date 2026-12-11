#pragma once

#include <Core/Memory/SharedPtr.h>
#include <UiCore/Element.h>
#include <UiFramework/Lists/TableRowSource.h>

namespace rocks::ui {

class ExpanderArrow;
class TextLabel;

} // namespace rocks::ui

namespace rocks::editor {

class SettingsView;

// 설정 범주 트리 행 높이다(트리 SetRowHeight와 행 ComputeDesiredSize가 같이 쓴다 — Asset Browser
// 폴더 행과 같다).
inline constexpr float SettingsTreeRowHeight = 22.0f;

// 설정 범주 트리 행이다(Docs/Design/RocksStrata 31장 세부 13 — UE SSettingsEditorCategoryTree):
// 들여쓰기 + 펼침 화살표 + 범주 또는 절 표시 이름. 고른 행은 선택 색 바탕이다.
class SettingsTreeRow final : public ui::Element {
    ROCKS_UI_ELEMENT(SettingsTreeRow, ui::Element)

public:
    // view는 행보다 오래 산다(트리를 쥔 보기).
    SettingsTreeRow(Allocator& allocator, SettingsView& view) noexcept;
    ~SettingsTreeRow() noexcept override;

    // 부품을 만든다. 오류: 할당 실패, 두 번 부르면 AlreadyExists.
    Result<void> Initialize() noexcept;

    // item(범주 또는 절 키)을 보인다. 오류: Initialize 전·모르는 키 NotReady, 셰이핑 오류(Warning을
    // 남긴다).
    Result<void> Bind(ui::TableItem item) noexcept;
    void SetSelected(bool selected) noexcept;

    Vec2 ComputeDesiredSize(float scale) const noexcept override;
    Result<void> Arrange(const ui::Geometry& geometry) noexcept override;
    Result<void> OnPaint(ui::PaintList& list, int32 layer) const noexcept override;

private:
    Allocator& allocator_;
    SettingsView& view_;
    SharedPtr<ui::ExpanderArrow> expander_;
    SharedPtr<ui::TextLabel> name_;
    ui::TableItem item_{};
    bool selected_ = false;
    bool initialized_ = false;
};

} // namespace rocks::editor
