#pragma once

#include <Core/Math/Rect.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Text/String.h>
#include <GraphView/GraphNodeStyle.h>
#include <NodeGraph/GraphDocument.h>
#include <UiCore/Element.h>

namespace rocks::ui {

class TextLabel;
class TextShaper;

} // namespace rocks::ui

namespace rocks::editor {

// 제목 띠 색은 주석 색에 이 값을 곱한 것이다(UE TitleBarColorMultiplier).
inline constexpr float GraphCommentTitleTint = 0.6f;
// 제목 글자 둘레 여백이다(왼쪽·위·오른쪽·아래 — UE 바깥 3 + 제목 띠 (10, 5, 5, 3)).
inline constexpr GraphMargin GraphCommentTitlePadding{13.0f, 8.0f, 8.0f, 6.0f};
// 제목 글자의 그림자다(UE Graph.CommentBlock.Title).
inline constexpr Vec2 GraphCommentTitleShadowOffset{1.5f, 1.5f};
inline constexpr LinearColor GraphCommentTitleShadowColor{0.0f, 0.0f, 0.0f, 0.7f};
// 이보다 밝은 글자에만 그림자를 둔다.
inline constexpr float GraphCommentShadowTextLuminance = 0.5f;
// 제목 글자를 접는 폭은 상자 폭에서 이만큼 뺀 값이다(UE GetWrapAt).
inline constexpr float GraphCommentWrapInset = 32.0f;
// 오른쪽 아래 크기 조절 손잡이의 크기와 가장자리 간격이다(UE Comment_Handle 16·Fudge 3).
inline constexpr float GraphCommentHandleSize = 16.0f;
inline constexpr float GraphCommentHandleInset = 3.0f;
// 말풍선 글을 접는 폭이다(화면 px).
inline constexpr float GraphCommentBubbleWrap = 400.0f;

// 주석 상자 하나의 그림이다(Docs/Design/NodeGraph 11.4.12절 NG6b1 — UE SGraphNodeComment). 바탕을
// 주석 색으로, 위쪽 제목 띠를 그 색의 0.6배로 칠하고 제목을 상자 폭에서 접어 그린다. 축소한
// 보기에서는 제목을 말풍선으로 상자 위에 확대율과 상관없는 크기로 보인다(GD-V96). 포인터는
// 받지 않는다(적중은 캔버스가 상자와 제목 높이로 판정한다).
//
// 수명: 주석 층이 자식으로 쥔다. 소유 스레드 전용이다.
class GraphCommentElement final : public ui::Element {
    ROCKS_UI_ELEMENT(GraphCommentElement, Element)

public:
    GraphCommentElement(Allocator& allocator, SharedPtr<ui::TextShaper> shaper) noexcept;

    // 주석 내용을 넣는다. 글과 글꼴 크기, 색이 같으면 레이블을 다시 만들지 않는다(옮기는 동안
    // 매번 불러도 싸다). 오류: 할당·셰이핑 실패(자리와 크기는 새 값이다).
    Result<void> SetContent(const nodegraph::CommentBox& comment,
                            const GraphNodeStyle& style) noexcept;

    void SetSelected(bool selected) noexcept;
    // 보기 배율과, 말풍선을 보일 만큼 축소했는지다(배치 전에 층이 부른다).
    void SetBubbleView(float zoom, bool zoomedOut) noexcept;
    // 지금 보이는 말풍선 상자의 크기다(화면 px — 없으면 0). 상자 왼쪽 위에서 BubbleLift만큼 위에
    // 아래 변이 놓인다.
    Vec2 BubbleSize() const noexcept;

    float BubbleLift() const noexcept {
        return style_.bubbleGap;
    }

    bool Selected() const noexcept {
        return selected_;
    }

    Guid CommentId() const noexcept {
        return id_;
    }

    // 그래프 좌표의 상자다(음수 크기는 0으로 본다).
    Box2<float> Bounds() const noexcept {
        return Box2<float>(position_, position_ + size_);
    }

    // 제목 띠 아래 끝이다(상자 위에서 — 측정한 뒤의 값, 상자 높이를 넘지 않는다).
    float TitleHeight() const noexcept;

    bool MovesContents() const noexcept {
        return movesContents_;
    }

    StringView TitleText() const noexcept {
        return text_.View();
    }

    // 선택 테두리가 상자 밖으로 나가는 거리다(그래프 단위).
    float OutlineReach() const noexcept {
        return style_.selectionOutlineGap + style_.selectionOutlineWidth;
    }

    Vec2 ComputeDesiredSize(float) const noexcept override;
    Result<void> Arrange(const ui::Geometry& geometry) noexcept override;
    Result<void> OnPaint(ui::PaintList& list, int32 layer) const noexcept override;

private:
    // 제목 레이블을 다시 만든다.
    Result<void> RebuildTitle() noexcept;
    // 말풍선 레이블을 다시 만든다(말풍선이 꺼졌거나 글이 없으면 지운다).
    Result<void> RebuildBubble() noexcept;
    void ApplyBubbleVisibility() noexcept;
    LinearColor BubbleColor() const noexcept;
    Result<void> PaintBubble(ui::PaintList& list, int32 layer) const noexcept;

    Allocator& allocator_;
    SharedPtr<ui::TextShaper> shaper_;
    SharedPtr<ui::TextLabel> title_;
    SharedPtr<ui::TextLabel> bubble_;
    GraphNodeStyle style_;
    Guid id_;
    Vec2 position_{};
    Vec2 size_{};
    String text_;
    LinearColor color_{};
    uint32 fontSize_ = 0;
    float zoom_ = 1.0f;
    bool zoomedOut_ = false;
    bool showBubble_ = false;
    bool colorBubble_ = false;
    bool movesContents_ = true;
    bool selected_ = false;
};

} // namespace rocks::editor
