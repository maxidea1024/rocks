#pragma once

#include <UiCore/Element.h>

namespace rocks::ui {

// 속성 행 앞 들여쓰기 띠다(Docs/Design/UiToolkit 35.3절 — UE SDetailRowIndent): 깊이 한 단계마다
// 16 px 띠를 그 단계 바탕색(깊이별 밝힘)으로 칠하고 띠 위에 2 px 그림자를 얹는다. 범주 바로 아래
// (깊이 1)는 폭 0이다. 누름은 받지 않는다.
class PropertyGridRowIndent final : public Element {
    ROCKS_UI_ELEMENT(PropertyGridRowIndent, Element)

public:
    explicit PropertyGridRowIndent(Allocator& allocator) noexcept;

    // 항목 깊이(범주 0)다.
    void SetDepth(uint32 depth) noexcept;
    uint32 Depth() const noexcept;
    Vec2 ComputeDesiredSize(float scale) const noexcept override;
    Result<void> OnPaint(PaintList& list, int32 layer) const noexcept override;

private:
    uint32 depth_ = 0;
};

// 깊이 depth 행 바탕을 sRGB로 밝힌 색이다(UE PropertyEditorConstants::GetRowBackgroundColor — 0→3→0
// 왕복). 행 바탕과 들여쓰기 띠가 같이 쓴다.
LinearColor PropertyGridDepthColor(LinearColor base, uint32 depth) noexcept;

} // namespace rocks::ui
