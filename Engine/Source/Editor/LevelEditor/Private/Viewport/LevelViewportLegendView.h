#pragma once

#include "LevelViewportLegend.h"

#include <Core/Memory/SharedPtr.h>
#include <UiCore/Element.h>

namespace rocks::ui {

class TextLabel;
class TextShaper;

} // namespace rocks::ui

namespace rocks::editor {

// 레벨 viewport 왼쪽 위의 보기 모드 범례다(Docs/Design/Ignis 14.19.7절): 줄마다 색 칸과 이름, 그
// 아래에 안내 글 하나. 보일 것이 없으면 접힌다. 누름은 아래의 viewport가 받는다.
//
// 사용 예(viewport 패널):
//   (void)legend->SetViewMode(viewport.ViewMode());
//   legend->SetNoteVisible(views.IsMissingTexelStates());
class LevelViewportLegendView final : public ui::Element {
    ROCKS_UI_ELEMENT(LevelViewportLegendView, Element)

public:
    LevelViewportLegendView(Allocator& allocator, SharedPtr<ui::TextShaper> shaper) noexcept;

    // 레이블을 짓는다. 오류: shaper가 없으면 InvalidArgument, 할당 실패.
    Result<void> Initialize() noexcept;

    // 범례를 mode의 것으로 바꾼다(같으면 아무 일도 없다). 실패하면 접히고, 다음에 다른 모드로 바꿀
    // 때 다시 짓는다.
    Result<void> SetViewMode(render::RenderViewMode mode) noexcept;
    // texel 상태가 없다는 안내 글의 보임이다. Lightmap Texel State가 아니면 보이지 않는다.
    void SetNoteVisible(bool visible) noexcept;

    usize RowCount() const noexcept {
        return rowCount_;
    }

    // 보이는 줄의 글과 색이다(시험 — index < RowCount()).
    StringView RowText(usize index) const noexcept;
    const LinearColor& RowColor(usize index) const noexcept {
        return colors_[index];
    }

    bool IsNoteShown() const noexcept;

    Vec2 ComputeDesiredSize(float scale) const noexcept override;
    Result<void> Arrange(const ui::Geometry& geometry) noexcept override;
    Result<void> OnPaint(ui::PaintList& list, int32 layer) const noexcept override;

private:
    // 보이는 것에 맞춰 레이블과 이 요소를 펴고 접는다.
    void UpdateVisibility() noexcept;
    float RowHeight(usize index) const noexcept;

    Allocator& allocator_;
    SharedPtr<ui::TextShaper> shaper_;
    SharedPtr<ui::TextLabel> labels_[LevelViewportLegendMaxRows];
    LinearColor colors_[LevelViewportLegendMaxRows];
    SharedPtr<ui::TextLabel> note_;
    render::RenderViewMode mode_ = render::RenderViewMode::Lit;
    usize rowCount_ = 0;
    bool isNoteWanted_ = false;
};

} // namespace rocks::editor
