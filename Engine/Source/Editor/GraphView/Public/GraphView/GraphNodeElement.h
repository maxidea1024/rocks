#pragma once

#include <Core/Containers/Array.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Optional.h>
#include <GraphView/GraphAdvancedArrowState.h>
#include <GraphView/GraphHit.h>
#include <GraphView/GraphNodeContent.h>
#include <GraphView/GraphNodeButton.h>
#include <GraphView/GraphNodeLayout.h>
#include <GraphView/GraphNodeStyle.h>
#include <GraphView/GraphZoomLevels.h>
#include <UiCore/Element.h>
#include <UiFramework/Application/Platform.h>

namespace rocks::ui {

class Image;
class TextLabel;
class TextShaper;

} // namespace rocks::ui

namespace rocks::editor {

class GraphInnerPinHost;
class GraphInnerPinsElement;
class GraphNodeBoundsSink;
class GraphPinValueEditor;
class GraphPinValueSink;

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
// 핀 값 편집기(11.4.7절 NG5e2 GD-V52–GD-V54): 내용의 입력 핀 값(kind None이 아님)마다 편집기 자식을
// 핀 줄 editor 상자에 둔다. 편집기만 적중한다(누름이 캔버스보다 먼저 간다). 다시 채우면 (핀 key,
// kind)가 같은 편집기는 다시 쓰고 값만 갱신한다. Medium 미만에서는 숨기되 배치 크기는 그대로이고,
// 숨기기 전에 초점 있는 칸을 확정한다. 반영은 SetPinValueHost로 받은 sink로 간다(없으면 편집기가
// 꺼진 채 보인다).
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

    // hover 테두리를 켠다(Docs/Design/NodeGraph 11.4.10절 — 노드는 포인터를 받지 않으므로 캔버스가
    // capture 없는 이동의 적중으로 정한다). 선택 테두리가 있으면 그것만 그린다. 같으면 아무것도
    // 하지 않는다.
    void SetHovered(bool hovered) noexcept;

    // 캔버스가 건 hover 상태다(선택 중이어도 참일 수 있다 — 그때 테두리는 선택 테두리만).
    bool Hovered() const noexcept {
        return hovered_;
    }

    // 고급 화살표 줄 단추 바탕을 정한다(11.4.11절 ME0c — 캔버스가 hover·누름으로 정한다). 화살표
    // 줄이 없으면 바탕을 그리지 않는다. 내용을 다시 채우면(SetContent) Normal로 돌아간다. 같으면
    // 아무것도 하지 않는다.
    //
    // 사용 예:
    //   element->SetAdvancedArrowState(GraphAdvancedArrowState::Hovered);
    void SetAdvancedArrowState(GraphAdvancedArrowState state) noexcept;

    GraphAdvancedArrowState AdvancedArrowState() const noexcept {
        return ButtonState(GraphNodeButton::AdvancedPins);
    }

    // button의 바탕이다(규칙은 SetAdvancedArrowState와 같다).
    void SetButtonState(GraphNodeButton button, GraphAdvancedArrowState state) noexcept;
    GraphAdvancedArrowState ButtonState(GraphNodeButton button) const noexcept;

    // 편집기의 미리보기로 이 노드를 보고 있는가다(GD-V144). 켜면 제목이 강조색이다. 크기는
    // 그대로다. 내용을 다시 채워도 남는다.
    void SetPreviewed(bool previewed) noexcept;

    bool IsPreviewed() const noexcept {
        return previewed_;
    }

    // 본문 Element를 넣는다(null이면 뗀다). 내용의 bodyShown이 참일 때 Layout().body 자리에 놓는다.
    // 내용을 다시 채워도 남는다. 오류: 자식으로 넣지 못함(본문 없이 남는다).
    //
    // 사용 예:
    //   (void)element->SetBody(source->MakeBody(node).Value());
    Result<void> SetBody(const SharedPtr<ui::Element>& body) noexcept;

    ui::Element* Body() const noexcept {
        return body_.Get();
    }

    // 실행 칸의 내용을 넣는다(11.4.24절 GD-V182 — null이면 뗀다). 내용의 liveSize가 0이 아닐 때
    // Layout().live 자리에 놓는다. 상세 등급이 Medium보다 낮으면 숨기고 자리는 남긴다. 내용을 다시
    // 채워도 남는다. 오류: 자식으로 넣지 못함(내용 없이 남는다).
    //
    // 사용 예:
    //   (void)element->SetLiveContent(source->MakeLiveContent(node).Value());
    Result<void> SetLiveContent(const SharedPtr<ui::Element>& content) noexcept;

    ui::Element* LiveContent() const noexcept {
        return liveContent_.Get();
    }

    // 도는 세기(0에서 1)와 연결 노드의 진행(없으면 비었다)이다(11.4.24절 GD-V178). 테두리 노드의
    // 테두리와 본문, 연결 노드의 원과 호가 바뀐다. 크기와 투명도는 그대로다. 내용을 다시 채워도
    // 남는다. 같으면 아무것도 하지 않는다.
    void SetActivity(float level, const Optional<float>& progress) noexcept;

    float ActivityLevel() const noexcept {
        return activityLevel_;
    }

    const Optional<float>& ActivityProgress() const noexcept {
        return activityProgress_;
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

    // 노드 전체가 이을 수 없는가다(테두리 노드 — 핀의 그림이 없어 캔버스가 노드를 통째로 흐리게
    // 한다). 핀의 흐림과 함께 지워진다. 그리는 것은 캔버스가 정하는 투명도다.
    void SetNodeDimmed(bool dimmed) noexcept {
        nodeDimmed_ = dimmed;
    }

    bool NodeDimmed() const noexcept {
        return nodeDimmed_;
    }

    // 연결 노드의 그림이 볼 방향이다(길이 1, 화살표의 진행 방향). 다른 꼴에는 쓰지 않는다. 내용을
    // 다시 채워도 남는다. 같으면 아무것도 하지 않는다.
    void SetLinkDirection(Vec2 direction) noexcept;

    Vec2 LinkDirection() const noexcept {
        return linkDirection_;
    }

    // 연결 노드의 바탕을 강조색으로 바꾼다(GD-V171 — 올렸거나 출발 노드를 올렸다). 다른 꼴에는 쓰지
    // 않는다. 내용을 다시 채워도 남는다. 같으면 아무것도 하지 않는다.
    void SetLinkLit(bool lit) noexcept;

    bool LinkLit() const noexcept {
        return linkLit_;
    }

    // 포인터가 올라간 핀과 표시한 핀이다(11.4.15절 GD-V129 — 바탕을 칠한다). 이 노드의 핀이 아니면
    // 그리지 않는다. 내용을 다시 채워도 남고, 핀이 사라지면 그리지 않는다. 재경유 점은 두 핀 가운데
    // 어느 쪽이든 점에 칠한다. 테두리 노드는 테두리가 밝아진다.
    //
    // 사용 예:
    //   element->SetPinCues(hovered, {});
    void SetPinCues(const Optional<GraphPinRef>& hovered,
                    const Optional<GraphPinRef>& marked) noexcept;

    const Optional<GraphPinRef>& HoveredPinCue() const noexcept {
        return hoveredPinCue_;
    }

    const Optional<GraphPinRef>& MarkedPinCue() const noexcept {
        return markedPinCue_;
    }

    // 재경유 점의 색을 정한다(11.4.15절 GD-V122 — 캔버스가 사슬을 거슬러 정한다). inactive면 쓰이지
    // 않는 핀 색으로 그린다. 내용을 다시 채우면(SetContent) 출력 핀 색으로 돌아간다. 재경유 점이
    // 아니면 그리기에 쓰이지 않는다. 같으면 아무것도 하지 않는다.
    //
    // 사용 예:
    //   element->SetRerouteColor(source.color, source.inactive);
    void SetRerouteColor(LinearColor color, bool inactive) noexcept;

    // 지금 그리는 재경유 점의 색이다(시험·진단).
    LinearColor RerouteColor() const noexcept {
        return rerouteInactive_ ? style_.inactivePinColor : rerouteColor_;
    }

    const GraphNodeContent& Content() const noexcept {
        return content_;
    }

    // 핀 값 편집기의 반영 곳(캔버스 — null이면 편집기를 끈다)과 글 칸 clipboard다. 다음
    // SetContent부터 쓴다. sink는 이 Element보다 오래 살아야 한다.
    void SetPinValueHost(GraphPinValueSink* sink, ui::Platform platform) noexcept;
    // 안쪽 핀의 편집을 받을 곳이다(캔버스 — null이면 고칠 수 없다). 다음 SetContent부터 쓴다.
    void SetInnerPinHost(GraphInnerPinHost* host) noexcept;
    // 안쪽 핀 그림의 상자다(노드 로컬 — 없으면 비었다).
    Optional<Box2<float>> InnerPinBox(const GraphInnerPinRef& pin) const noexcept;
    // 안쪽 핀의 보이는 값 칸이다(없으면 null — 시험·진단).
    ui::Element* InnerPinValueEditor(const GraphInnerPinRef& pin) const noexcept;
    // 값 편집기를 보이거나 숨긴다(크기는 그대로다 — 11.4.16절 GD-V135). 숨은 편집기는 초점을 받지
    // 않는다. 초점 있는 칸은 숨기기 전에 FlushPinValueEdits로 확정한다. 내용을 다시 채워도 남는다.
    void SetEditorsShown(bool shown) noexcept;
    // index번째 입력 핀의 값 편집기다(없으면 null — 시험·진단).
    ui::Element* PinValueEditorAt(usize index) const noexcept;
    // 초점 있는 값 편집기 칸을 확정한다(초점을 캔버스로 돌린다).
    void FlushPinValueEdits() noexcept;
    // 편집기를 sink에서 끊는다(열린 색 bracket은 되돌린다 — sink가 먼저 사라질 때, 캔버스 소멸).
    void DetachPinValueEditors() noexcept;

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

    // 노드 상자 밖으로 그리는 폭이다(위는 보이는 말풍선, 옆과 아래는 말풍선·재경유 점의 오류 줄이
    // 넘치는 만큼 — 노드 층이 화면 밖 판정에 더한다, 그래프 단위). 말풍선은 숨는 상세 등급에서도
    // 센다(11.4.16절 GD-V133 — 배율이 상자를 바꾸지 않는다).
    GraphMargin PaintOverhang() const noexcept;

    // 자리를 바꾸거나 다시 측정할 때마다 알릴 곳이다(노드 층 — 11.4.16절 GD-V133, null이면 알리지
    // 않는다). key는 그대로 돌려준다. sink는 이 Element보다 오래 살거나 먼저 null로 바꿔야 한다.
    void SetBoundsSink(GraphNodeBoundsSink* sink, uint32 key) noexcept;

    Vec2 ComputeDesiredSize(float scale) const noexcept override;
    Result<void> Arrange(const ui::Geometry& geometry) noexcept override;
    Result<void> OnPaint(ui::PaintList& list, int32 layer) const noexcept override;

private:
    Result<SharedPtr<ui::TextLabel>> MakeLabel(const Text& text, const ui::FontStyle& font,
                                               LinearColor color) noexcept;
    Result<void> MakeNestedIssue() noexcept;
    void RemoveLabels() noexcept;
    // 편집기를 내용에 맞춘다(같은 핀·kind는 다시 쓰고, 나머지는 끊고 뗀다).
    Result<void> ReconcileEditors() noexcept;
    void RemoveEditor(GraphPinValueEditor& editor) noexcept;
    // 안쪽 핀을 내용에 맞춘다(없으면 뗀다).
    Result<void> ReconcileInnerPins() noexcept;
    void ApplyDetail() noexcept;
    Result<void> MakeAddPinLabels() noexcept;
    LinearColor AddPinTextColor(GraphNodeButton button) const noexcept;
    // 핀을 더하는 단추 하나다(글자는 자식 레이블이다).
    Result<void> PaintAddPin(ui::PaintList& list, int32 layer, const ui::Geometry& geometry,
                             const GraphAddPinLayout& button,
                             GraphAdvancedArrowState state) const noexcept;
    Result<void> PaintButtonFill(ui::PaintList& list, int32 layer, const ui::Geometry& geometry,
                                 const Box2<float>& box,
                                 GraphAdvancedArrowState state) const noexcept;
    Result<void> PaintButtonIcon(ui::PaintList& list, int32 layer, const ui::Geometry& geometry,
                                 const Box2<float>& box, const ui::VectorImageKey& icon, bool lit,
                                 GraphAdvancedArrowState state) const noexcept;
    void ApplyEditorsShown() noexcept;
    // 말풍선이 켜져 있는지다(상세 등급은 보지 않는다).
    bool HasBubble() const noexcept;
    bool BubbleShown() const noexcept;
    // 배치를 정하고 노드 크기를 돌려준다(실패는 Warning과 크기 0).
    Vec2 MeasureLayout() const noexcept;
    // 오류 줄이 경고(노랑) 모양인지다 — 핀 목록 문제 없이 오류 아닌 진단 표지만 있을 때다(GD-V34).
    bool IssueIsWarning() const noexcept;
    Vec2 LabelSize(const SharedPtr<ui::TextLabel>& label) const noexcept;
    // 핀 그림 아이콘 하나를 그림 상자에 핀 색으로 그린다(dimmed는 연결 drag의 이을 수 없는 핀).
    Result<void> PaintPin(ui::PaintList& list, int32 layer, const ui::Geometry& geometry,
                          const GraphNodePinContent& pin, const GraphPinRowLayout& row,
                          bool dimmed) const noexcept;
    Result<void> PaintPinIcon(ui::PaintList& list, int32 layer, const ui::Geometry& geometry,
                              nodegraph::PinKind kind, bool connected, LinearColor base,
                              const Box2<float>& icon, bool dimmed) const noexcept;
    // 올라간 핀과 표시한 핀의 바탕이다(핀 그림보다 먼저 그린다).
    Result<void> PaintPinCues(ui::PaintList& list, int32 layer,
                              const ui::Geometry& geometry) const noexcept;
    // 재경유 점이다. 한쪽 핀이라도 연결이 있으면 채운 그림이고, 두 핀이 다 흐릴 때만 흐리다.
    Result<void> PaintReroute(ui::PaintList& list, int32 layer,
                              const ui::Geometry& geometry) const noexcept;
    // 테두리 노드와 연결 노드의 그림이다(GraphNodeFormPaint.cpp — 11.4.23절).
    Result<void> PaintBorderNode(ui::PaintList& list, int32 layer,
                                 const ui::Geometry& geometry) const noexcept;
    Result<void> PaintLinkNode(ui::PaintList& list, int32 layer,
                               const ui::Geometry& geometry) const noexcept;
    Result<void> PaintLinkBadge(ui::PaintList& list, int32 layer, const ui::Geometry& geometry,
                                LinearColor fill, LinearColor color) const noexcept;
    // 연결 노드의 원 밖에 진행의 호를 그린다. 위에서 시작해 시계 방향이다.
    Result<void> PaintLinkProgress(ui::PaintList& list, int32 layer,
                                   const ui::Geometry& geometry) const noexcept;
    // 흰 그림 하나를 color로 칠한다. 키가 없으면 아무것도 하지 않는다.
    Result<void> PaintNodeIcon(ui::PaintList& list, int32 layer, const ui::Geometry& geometry,
                               const ui::VectorImageKey& icon, LinearColor color) const noexcept;
    // 끄거나 반투명한 노드의 알파 배율이다.
    float FormAlpha() const noexcept;
    // 본문의 모서리다. 테두리 노드면 테두리 안쪽의 것이다.
    float BodyCornerRadius() const noexcept;
    // 테두리에 포인터가 올라갔거나 이을 대상인가다.
    bool BorderLit() const noexcept;
    // 오류 줄 바탕과 앞 아이콘이다(글자는 자식 레이블이다).
    Result<void> PaintIssueRow(ui::PaintList& list, int32 layer,
                               const ui::Geometry& geometry) const noexcept;
    LinearColor TitleTextColor() const noexcept;
    LinearColor TitleDetailsColor() const noexcept;
    // 단추 하나다(바탕과 아이콘). 바탕이 있거나 lit이면 아이콘이 흰색이다.
    Result<void> PaintButton(ui::PaintList& list, int32 layer, const ui::Geometry& geometry,
                             const Box2<float>& box, const ui::VectorImageKey& icon, bool lit,
                             GraphAdvancedArrowState state) const noexcept;
    // 화살표 단추다(open이면 chevron이 위를 가리킨다).
    Result<void> PaintArrowButton(ui::PaintList& list, int32 layer, const ui::Geometry& geometry,
                                  const Box2<float>& box, bool open,
                                  GraphAdvancedArrowState state) const noexcept;
    // 흐림 표의 칸 번호다(입력 다음 출력 — 범위 밖이면 비었다).
    Optional<usize> PinDimSlot(nodegraph::PinDirection direction, usize index) const noexcept;

    Allocator& allocator_;
    SharedPtr<ui::TextShaper> shaper_;
    GraphNodeContent content_;
    GraphNodeStyle style_;
    GraphDetail detail_ = GraphDetail::Default;
    bool selected_ = false;
    bool hovered_ = false;
    // GraphNodeButton 차례다.
    GraphAdvancedArrowState buttonStates_[GraphNodeButtonCount] = {};
    bool previewed_ = false;
    // 흐린 핀 표다(입력 다음 출력 — 처음 흐릴 때 핀 수만큼 늘린다).
    Array<bool> pinDims_;
    bool nodeDimmed_ = false;
    Vec2 linkDirection_{1.0f, 0.0f};
    bool linkLit_ = false;
    Optional<GraphPinRef> hoveredPinCue_;
    Optional<GraphPinRef> markedPinCue_;
    LinearColor rerouteColor_;
    bool rerouteInactive_ = false;
    uint64 fillRevision_ = 0;
    Vec2 graphPosition_{};
    // 측정 때 정한 배치다(ComputeDesiredSize가 const라 mutable).
    mutable GraphNodeLayout layout_;
    // 레이블이다(핀 레이블은 입력 다음 출력 순, 이름 없는 핀은 빈 칸).
    SharedPtr<ui::TextLabel> titleLabel_;
    SharedPtr<ui::TextLabel> titleDetailsLabel_;
    Array<SharedPtr<ui::TextLabel>> pinLabels_;
    SharedPtr<ui::TextLabel> addInputLabel_;
    SharedPtr<ui::TextLabel> addOutputLabel_;
    SharedPtr<ui::TextLabel> bannerLabel_;
    SharedPtr<ui::TextLabel> errorLabel_;
    SharedPtr<ui::TextLabel> bubbleLabel_;
    // 하위 그래프 안의 진단 그림이다(툴팁이 있어 적중한다).
    SharedPtr<ui::Image> nestedIssue_;
    // 입력 핀 줄마다의 값 편집기다(없으면 빈 칸 — 입력 핀 수만큼).
    Array<SharedPtr<GraphPinValueEditor>> editors_;
    bool editorsShown_ = true;
    // 안쪽 핀이다(없는 노드면 비었다).
    SharedPtr<GraphInnerPinsElement> innerPins_;
    GraphInnerPinHost* innerPinHost_ = nullptr;
    // 도메인 본문이다(펼치지 않았거나 만들지 못했으면 비었다).
    SharedPtr<ui::Element> body_;
    // 실행 칸의 내용이다.
    SharedPtr<ui::Element> liveContent_;
    float activityLevel_ = 0.0f;
    Optional<float> activityProgress_;
    GraphPinValueSink* pinValueSink_ = nullptr;
    ui::Platform platform_{};
    GraphNodeBoundsSink* boundsSink_ = nullptr;
    uint32 boundsKey_ = 0;
};

} // namespace rocks::editor
