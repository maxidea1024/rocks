#pragma once

#include <Core/Containers/Array.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Optional.h>
#include <GraphView/GraphNodeContent.h>
#include <GraphView/GraphNodeLayout.h>
#include <GraphView/GraphNodeStyle.h>
#include <GraphView/GraphZoomLevels.h>
#include <UiCore/Element.h>

namespace rocks::ui {

class TextLabel;
class TextShaper;

} // namespace rocks::ui

namespace rocks::editor {

// 연결 drag 중 이을 수 없는 핀 색에 곱하는 값이다(Docs/Design/NodeGraph 11.4절 NG5d GD-V29 — UE
// FKismetConnectionDrawingPolicy::SetIncompatiblePinDrawState ReleasedColor).
inline constexpr LinearColor GraphIncompatiblePinTint{0.25f, 0.25f, 0.25f, 0.5f};

// 그래프 노드 하나의 기본 시각이다(Docs/Design/NodeGraph 11.4절 NG5b·GD-V13·GD-V14 — UE
// SGraphNode·SGraphNodeDefault). 내용(GraphNodeContent)을 받아 제목·핀 이름·띠·오류·말풍선을 자식
// TextLabel로 두고, 측정할 때 ComputeGraphNodeLayout으로 배치를 정하며, 본문·제목 색 칸·핀 그림·
// 띠·오류·화살표를 절차적으로 그린다(그림자는 노드 층 — GD-V17, 선택 노드는 자기 그림자와 선택
// 테두리를 직접 그린다 — NG5c). 단위는 그래프 좌표이고 확대는
// 부모(노드 층)의 layout 변환이다. 자신은 적중하지 않고(SelfHitTestInvisible) 레이블도 적중하지
// 않는다 — 포인터는 캔버스가 받는다.
//
// LOD(GD-V7): Low 이하는 핀 이름을 그리지 않고(자리는 남김), Lowest는 제목 글자 대신 제목 색
// 막대다. 말풍선은 Medium 이상이다.
//
// 수명: 캔버스가 만들고 쥔다. 소유 스레드 전용이다.
class ROCKS_GRAPHVIEW_API GraphNodeElement final : public ui::Element {
    ROCKS_UI_ELEMENT(GraphNodeElement, Element)

public:
    GraphNodeElement(Allocator& allocator, SharedPtr<ui::TextShaper> shaper) noexcept;
    ~GraphNodeElement() noexcept override;

    // 내용과 모양 값을 바꾸고 레이블을 다시 만든다(채움 횟수가 오른다). 오류: 레이블 셰이핑 오류,
    // 할당 실패(이전 레이블은 지워진 채일 수 있다 — 부른 쪽이 로그를 남긴다).
    Result<void> SetContent(GraphNodeContent&& content, const GraphNodeStyle& style) noexcept;

    // 그리기 상세 등급을 바꾼다(같으면 아무것도 하지 않는다).
    void SetDetail(GraphDetail detail) noexcept;

    // 선택 그림(자기 그림자·선택 테두리)을 켠다(캔버스가 선택·marquee 미리보기로 정한다 — 노드 층은
    // 선택 노드를 나중에 그린다). 같으면 아무것도 하지 않는다.
    void SetSelected(bool selected) noexcept;

    bool Selected() const noexcept {
        return selected_;
    }

    // 핀 하나를 흐리게 그린다(연결 drag의 이을 수 없는 핀 — GD-V29, 핀 색에
    // GraphIncompatiblePinTint를 곱한다). index는 그 방향 핀 줄 번호다(범위 밖은 무시). 내용을 다시
    // 채우면(SetContent) 모두 지워진다 — 캔버스가 다시 넣는다. 할당 실패는 Warning 로그와 함께
    // 흐리지 않은 채다.
    //
    // 사용 예:
    //   element->SetPinDimmed(nodegraph::PinDirection::Input, 0, true);
    void SetPinDimmed(nodegraph::PinDirection direction, usize index, bool dimmed) noexcept;
    // 흐림을 모두 지운다.
    void ClearPinDimming() noexcept;
    bool PinDimmed(nodegraph::PinDirection direction, usize index) const noexcept;

    const GraphNodeContent& Content() const noexcept {
        return content_;
    }

    // 마지막 측정의 배치다(노드 로컬 — 측정 전이면 크기 0).
    const GraphNodeLayout& Layout() const noexcept {
        return layout_;
    }

    // SetContent를 부른 횟수다(증분 갱신 시험·진단).
    uint64 FillRevision() const noexcept {
        return fillRevision_;
    }

    // 그래프 좌표의 노드 왼쪽 위다(NodeLayout::position — 노드 층이 확대 변환과 함께 쓴다). 바꾸면
    // 부모 배치를 다시 한다.
    void SetGraphPosition(Vec2 position) noexcept;

    Vec2 GraphPosition() const noexcept {
        return graphPosition_;
    }

    GraphDetail Detail() const noexcept {
        return detail_;
    }

    // 노드 상자 위로 그리는 높이다(보이는 말풍선 — 노드 층이 화면 밖 판정에 더한다, 그래프 단위).
    float TopOverhang() const noexcept;

    Vec2 ComputeDesiredSize(float scale) const noexcept override;
    Result<void> Arrange(const ui::Geometry& geometry) noexcept override;
    Result<void> OnPaint(ui::PaintList& list, int32 layer) const noexcept override;

private:
    Result<SharedPtr<ui::TextLabel>> MakeLabel(const Text& text, const ui::FontStyle& font,
                                               LinearColor color) noexcept;
    void RemoveLabels() noexcept;
    void ApplyDetail() noexcept;
    bool BubbleShown() const noexcept;
    // 오류 줄이 경고(노랑) 모양인지다 — 핀 목록 문제 없이 오류 아닌 진단 표지만 있을 때다(GD-V34).
    bool IssueIsWarning() const noexcept;
    Vec2 LabelSize(const SharedPtr<ui::TextLabel>& label) const noexcept;
    Result<void> PaintPin(ui::PaintList& list, int32 layer, const ui::Geometry& geometry,
                          const GraphNodePinContent& pin, const GraphPinRowLayout& row,
                          nodegraph::PinDirection direction, bool dimmed) const noexcept;
    // 흐림 표의 칸 번호다(입력 다음 출력 — 범위 밖이면 비었다).
    Optional<usize> PinDimSlot(nodegraph::PinDirection direction, usize index) const noexcept;

    Allocator& allocator_;
    SharedPtr<ui::TextShaper> shaper_;
    GraphNodeContent content_;
    GraphNodeStyle style_;
    GraphDetail detail_ = GraphDetail::Default;
    bool selected_ = false;
    // 흐린 핀 표다(입력 다음 출력 — 처음 흐릴 때 핀 수만큼 늘린다).
    Array<bool> pinDims_;
    uint64 fillRevision_ = 0;
    Vec2 graphPosition_{};
    // 측정 때 정한 배치다(ComputeDesiredSize가 const라 mutable).
    mutable GraphNodeLayout layout_;
    // 레이블이다(핀 레이블은 입력 다음 출력 순, 이름 없는 핀은 빈 칸).
    SharedPtr<ui::TextLabel> titleLabel_;
    Array<SharedPtr<ui::TextLabel>> pinLabels_;
    SharedPtr<ui::TextLabel> bannerLabel_;
    SharedPtr<ui::TextLabel> errorLabel_;
    SharedPtr<ui::TextLabel> bubbleLabel_;
};

} // namespace rocks::editor
