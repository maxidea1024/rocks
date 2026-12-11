#pragma once

#include <Core/Memory/SharedPtr.h>
#include <UiCore/Element.h>
#include <UiFramework/Lists/TableRowSource.h>

namespace rocks::ui {

class ExpanderArrow;
class Frame;
class TextLabel;

} // namespace rocks::ui

namespace rocks::editor {

class ReferenceViewerPanel;

// Reference Viewer 트리 행 높이다(트리 SetRowHeight와 행 ComputeDesiredSize가 같이 쓴다 — Asset
// Browser 폴더 트리 행과 같다, UE SPathView 22).
inline constexpr float ReferenceViewerRowHeight = 22.0f;

// Reference Viewer 트리 행이다(Docs/Design/RocksStrata 33.14절 4): 들여쓰기 + 펼침 화살표 + 종류
// 아이콘 + 이름 + 흐린 이음 종류 글("Hard, Soft" — 뿌리는 없음). Missing 행은 경고 아이콘·경고색
// "Missing: {Id}", More 행은 흐린 "{Count} more"다. 패널이 행보다 오래 산다.
class ReferenceViewerTreeRow final : public ui::Element {
    ROCKS_UI_ELEMENT(ReferenceViewerTreeRow, ui::Element)

public:
    ReferenceViewerTreeRow(Allocator& allocator, ReferenceViewerPanel& panel) noexcept;
    ~ReferenceViewerTreeRow() noexcept override;

    // 부품을 만든다. 오류: 할당 실패, 두 번 부르면 AlreadyExists.
    Result<void> Initialize() noexcept;
    // item(모델 마디 키)을 보인다. 오류: Initialize 전 NotReady, 셰이핑 오류(Warning을 남긴다).
    Result<void> Bind(ui::TableItem item) noexcept;
    uint64 Key() const noexcept {
        return item_.key;
    }

    // 지금 보이는 이름·이음 종류 글이다(시험·self-test).
    StringView NameShown() const noexcept;
    StringView KindsShown() const noexcept;

    Vec2 ComputeDesiredSize(float scale) const noexcept override;
    Result<void> Arrange(const ui::Geometry& geometry) noexcept override;

private:
    Allocator& allocator_;
    ReferenceViewerPanel& panel_;
    SharedPtr<ui::ExpanderArrow> expander_;
    SharedPtr<ui::Frame> icon_;
    SharedPtr<ui::TextLabel> name_;
    SharedPtr<ui::TextLabel> kinds_;
    ui::TableItem item_{};
    bool initialized_ = false;
};

} // namespace rocks::editor
