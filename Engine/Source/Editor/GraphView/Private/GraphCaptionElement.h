#pragma once

#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <GraphView/GraphNodeStyle.h>
#include <Localization/Text.h>
#include <UiCore/Element.h>
#include <UiFramework/Text/TextLabel.h>
#include <UiFramework/Text/TextShaper.h>

namespace rocks::editor {

// 활동의 글 하나의 크기 상한이다(그래프 단위). 넘친 줄은 자르고 넘친 폭은 줄인다.
inline constexpr float GraphCaptionMaxWidth = 280.0f;
inline constexpr float GraphCaptionMaxLines = 6.0f;

// 노드 위에 뜨는 활동의 글 하나다(Docs/Design/NodeGraph 11.4.24절 GD-V179). 모양은 말풍선과 같고
// 바탕만 세기만큼 활동의 색에 가깝다. 적중하지 않는다.
//
// 수명: GraphCaptionLayer가 만들고 다시 쓴다.
class GraphCaptionElement final : public ui::Element {
    ROCKS_UI_ELEMENT(GraphCaptionElement, Element)

public:
    explicit GraphCaptionElement(Allocator& allocator) noexcept;

    // 레이블을 한 번 만든다. ellipsis는 여러 글이 함께 쓴다. 오류: 할당 실패.
    Result<void> Initialize(const SharedPtr<ui::TextLabel>& ellipsis) noexcept;
    // 글을 바꾼다. 오류: 글자 모양을 짓지 못함(앞의 글이 남는다).
    Result<void> SetCaption(const SharedPtr<ui::TextShaper>& shaper, const Text& text,
                            const GraphNodeStyle& style) noexcept;
    // 활동의 세기(0에서 1)다. 다시 그리기만 한다.
    void SetLevel(float level) noexcept;

    const ui::TextLabel& Label() const noexcept {
        return *label_;
    }

    LinearColor Fill() const noexcept;

    Vec2 ComputeDesiredSize(float scale) const noexcept override;
    Result<void> Arrange(const ui::Geometry& geometry) noexcept override;
    Result<void> OnPaint(ui::PaintList& list, int32 layer) const noexcept override;

private:
    void ApplyTextColor() noexcept;
    // 상한으로 자른 글의 크기다.
    Vec2 TextSize() const noexcept;

    Allocator& allocator_;
    SharedPtr<ui::TextLabel> label_;
    GraphNodeStyle style_;
    float level_ = 0.0f;
};

} // namespace rocks::editor
