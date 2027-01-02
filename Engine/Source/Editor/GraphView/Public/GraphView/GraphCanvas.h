#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/HashMap.h>
#include <Core/Containers/HashSet.h>
#include <Core/Containers/OrderedSet.h>
#include <Core/Delegate.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Optional.h>
#include <Core/Text/String.h>
#include <GraphView/GraphAdvancedArrowState.h>
#include <GraphView/GraphAssetField.h>
#include <GraphView/GraphCanvasClipboard.h>
#include <GraphView/GraphCanvasStyle.h>
#include <GraphView/GraphContextMenuContext.h>
#include <GraphView/GraphDropHandler.h>
#include <GraphView/GraphGrid.h>
#include <GraphView/GraphHit.h>
#include <GraphView/GraphNodeStyle.h>
#include <GraphView/GraphNodeTypeMenu.h>
#include <GraphView/GraphInnerPinHost.h>
#include <GraphView/GraphPinValueSink.h>
#include <GraphView/GraphPinValueWriter.h>
#include <GraphView/GraphNodeActivity.h>
#include <GraphView/GraphNodeActivitySource.h>
#include <GraphView/GraphNodeBodySource.h>
#include <GraphView/GraphNodeButton.h>
#include <GraphView/GraphNodeControls.h>
#include <GraphView/GraphNodeLiveContentSource.h>
#include <GraphView/GraphNodeMark.h>
#include <GraphView/GraphNodeMarkSource.h>
#include <GraphView/GraphPinPresenter.h>
#include <GraphView/GraphPinVisibility.h>
#include <GraphView/GraphPreviewWire.h>
#include <GraphView/GraphSliceLine.h>
#include <GraphView/GraphSwitch.h>
#include <GraphView/GraphViewModel.h>
#include <GraphView/GraphViewStates.h>
#include <GraphView/GraphViewTransform.h>
#include <GraphView/GraphVisualRegistry.h>
#include <GraphView/GraphWireActivity.h>
#include <GraphView/GraphWireCurve.h>
#include <GraphView/GraphWireLook.h>
#include <Localization/Text.h>
#include <NodeGraph/GraphConnectCheck.h>
#include <NodeGraph/GraphDiagnostic.h>
#include <NodeGraph/NodeNameCheck.h>
#include <NodeGraphTools/GraphActions.h>
#include <NodeGraphTools/GraphArrange.h>
#include <UiCore/Element.h>
#include <UiCore/FocusCause.h>
#include <UiFramework/Application/Commands.h>
#include <UiFramework/Application/Platform.h>
#include <UiFramework/Popups/MenuAnchor.h>

namespace rocks::ui {

class EditableTextBox;
class MenuBuilder;
class MenuPanel;
class TextLabel;
class TextShaper;
class UiTimer;

} // namespace rocks::ui

namespace rocks::nodegraph {

struct GraphFragment;

} // namespace rocks::nodegraph

namespace rocks::editor {

// 관련 없는 노드와 주석의 불투명도다(SetFadedItems — UE SGraphNode 0.5).
inline constexpr float GraphFadedOpacity = 0.5f;

class GraphActionDragOperation;
class GraphActionMenu;
struct GraphArrangeGroups;
struct GraphArrowEntry;
class GraphArrowLayer;
class GraphCaptionLayer;
class GraphCommentLayer;
struct GraphBoxItem;
struct GraphConnectLine;
struct GraphNodeContent;
struct GraphNodeToolTip;
class GraphNodeElement;
class GraphNodeLayer;
class GraphNodeMarkLayer;
class GraphOverlayLayer;
struct GraphPointerModifiers;
class GraphThumbnail;
class GraphWireLayer;

// 그래프 캔버스다(Docs/Design/NodeGraph 11.4절 NG5a — UE SNodePanel·SGraphPanel의 배경·이동·확대).
// 모델(GraphViewModel)의 그래프 하나를 보인다: 배경 채움과 격자(패널 좌표 — GD-V5·GD-V6), 오른쪽
// 버튼 끌기 pan(capture·커서 잠금 — GD-V4), 휠 확대(커서 점 고정, Ctrl로 1:1 위 — GD-V3), 전체
// 보기. 그래프를 바꾸면 그래프별 보기 상태(GraphViewStates)를 저장하고 꺼낸다(처음이면 크기가
// 정해진 뒤 전체 보기). 지금 그래프가 문서에서 사라지면 부모 또는 주 그래프로 돌아간다.
//
// 오른쪽 버튼을 움직임 문턱(PointerDragThreshold, 창 px) 안에서 떼면 문맥 메뉴 요청이다 — 처리기
// (SetOnContextMenu)가 있으면 처리기, 없으면 핀 위면 핀 문맥 메뉴, 노드 위면 노드 문맥 메뉴
// (NG5e2b — OpenPinContextMenu·OpenNodeContextMenu), 주석 제목·가장자리 위면 주석 메뉴
// (OpenCommentContextMenu), 빈 곳·연결선 위면 노드 생성
// 메뉴(OpenActionMenu — NG5e)를 연다. 끈 뒤 떼면 커서를 누른 그래프 점의 지금 자리(패널 안으로
// 자름)에 둔다(UE SoftwareCursorPosition).
//
// 노드(NG5b): 지금 그래프의 노드마다 GraphNodeElement를 노드 층에 둔다(GD-V17). 통지 콜백은 바뀐
// 노드만 모으고 다음 배치에서 읽기 한 번으로 그 노드만 다시 채운다(GD15 — 처음·그래프 전환·Reload·
// 등록표 변경·Set* 호출은 전부 다시 만든다). 적중은 위에 그린 노드부터 핀 위젯 상자(MediumDetail
// 이상) → 노드 상자 → 연결선(노드 밖에서만) → 없음이다(HitTestGraph).
//
// 연결선(NG5b2): 지금 그래프의 간선마다 연결선 표 한 줄을 노드 층 아래 연결선 층에 둔다(GD-V17).
// 끝점은 배치에서 노드 측정 상자로 정하고(패널 좌표 — GD-V6), 모양(색·두께)은 끝 노드를 채울 때
// 정한다. hover 핀(연결 있음)이나 hover 연결선이 있으면 닿은 선을 강조하고 나머지를 흐린다(GD-V15).
//
// 선택과 왼쪽 버튼 몸짓(NG5c): 선택 집합(노드 id, 선택한 순서 — 문서·undo 밖, GD-V20)을 쥔다.
// 노드를 누르면 클릭(움직임 문턱 안에서 떼기 — Shift 더하기·Ctrl 반전·없음 하나만) 또는 노드
// drag(격자 16 맞춤, 모델 bracket 하나 — undo 하나, Esc 취소), 빈 곳·연결선을 누르면 클릭(선택
// 비움) 또는 marquee(Ctrl 반전·Shift 더하기·Alt 빼기·없음 바꾸기 — 겹친 노드)다. 끄는 동안
// 가장자리에서 보기가 따라간다. 선택 노드는 위에 그리고 주황 테두리를 그린다. 키(초점이 있을 때):
// Home·방향키·Esc는 캔버스 키, 편집 명령(Delete·Ctrl+A·복사·붙여넣기·undo 등)은 SetCommands의 범위
// 명령 목록이다(NG5f1).
//
// 편집 명령(NG5f1 — Docs/Design/NodeGraph 11.4.8절 GD-V61–GD-V70): 셸 Generic 셋으로 범위 명령
// 목록을 만들고(SetCommands — UE SGraphEditorImpl GraphEditorCommands), 조각 JSON
// 클립보드(SetClipboard)로 Copy·Cut·Paste·Duplicate를 한다. 붙이는 자리는 마지막 포인터 이동의
// 그래프 점이다(PastePoint).
//
// 연결 drag(NG5d1): 핀을 누르면(수식키 없음·편집 가능) 그 핀에서 바로 연결 drag다. 미리보기 선이
// 커서를 따르고, 커서 아래 핀을 대상으로 판정(NodeGraph CheckConnection)해 피드백
// 상자(아이콘·문구)를 커서 옆에 띄우며, 이을 수 없는 핀을 흐리게 그린다. 대상 핀에 놓으면 Execute
// 하나(Create Pin Link)로 잇고, 핀 밖에 놓으면 drop 처리기(SetOnConnectionDrop)를, 처리기가 없으면
// 끈 핀으로 노드 생성 메뉴(NG5e)를 부른다. Esc·capture 상실·모델 닫힘은 버린다(문서는 끌기 전
// 그대로 — 옮기기는 누를 때 끊은 것을 되돌린다).
//
// 수식키(NG5d2): Alt 핀은 그 핀의 연결을 모두 끊고(Break Pin Links), Ctrl 핀은 연결을 끊어 건너편
// 핀들에서 끌며(옮기기 — bracket, 놓으면 undo 하나, 취소하면 원래대로), Shift 핀은 끊지 않고
// 건너편 핀들에서 끈다(복사). Alt 연결선은 그 연결을 끊고(Break Pin Link), Ctrl 연결선은 커서에
// 가까운 끝을 떼어 다른 끝 핀에서 끈다(옮기기).
//
// 핀 값(NG5e2 — Docs/Design/NodeGraph 11.4.7절 GD-V51–GD-V57): 노드 안 값 편집기의 반영을 받아
// 도메인 schema로 명령을 만들고(BuildPinValueCommands) Execute 하나로 보낸다(제목은 kind별 "Change
// … Pin Value"). 색은 실시간 bracket 하나다. Encode 거부는 Info 로그·편집기 사유, 모델 거부는
// Warning이고 편집기는 모델 값으로 되돌린다. 저장 값을 읽지 못한 핀은 (노드, 핀)마다 Warning 한
// 번이다. 키 초점이 캔버스 안 하위 요소(값 편집기)이면 캔버스 키를 받지 않는다(편집기 안 Delete·
// Ctrl+A는 캔버스 명령이 아니다).
//
// 수명: 모델 구독을 쥐고, 소멸·SetModel에서 뗀다. 소유 스레드 전용이다.
//
// 사용 예:
//   auto canvas = SharedPtr<GraphCanvas>::TryMake(allocator, allocator, shaper);
//   (void)canvas.Value()->SetModel(model);
//   canvas.Value()->SetOnViewChanged(GraphCanvas::ViewChangedHandler::CreateLambda(
//       [](const GraphViewTransform& view) noexcept { UpdateZoomLabel(view); }));
class ROCKS_GRAPHVIEW_API GraphCanvas final : public ui::Element,
                                              private GraphViewModelListener,
                                              private GraphPinValueSink,
                                              private GraphInnerPinHost {
    ROCKS_UI_ELEMENT(GraphCanvas, Element)

public:
    using ViewChangedHandler = Delegate<void(const GraphViewTransform&)>;
    // 문맥 메뉴 요청이다(인자는 누른 대상·자리·선택 — 처리기 안에서만 유효하다).
    using ContextMenuHandler = Delegate<void(const GraphContextMenuContext&)>;
    // 기본 문맥 메뉴 확장이다(묶음마다 그 묶음 끝·마지막에 section 빈 값으로 한 번 — GD-V60).
    using ExtendContextMenuHandler =
        Delegate<void(const GraphContextMenuContext&, ui::MenuBuilder&)>;
    // 선택 변경 알림이다(같은 집합이면 부르지 않는다).
    using SelectionChangedHandler = Delegate<void()>;
    // 두 번 누른 노드 id를 받는다.
    using NodeDoubleClickedHandler = Delegate<void(Guid)>;
    using PreviewNodeHandler = Delegate<void(Guid)>;
    using GraphSwitchedHandler = Delegate<void(const GraphSwitch&)>;
    // 이동 키와 단추다. 옮겼거나 목록을 열었으면 참이다.
    using NavigateHandler = Delegate<bool(GraphNavigation)>;
    // 그 이동을 지금 할 수 있는지다.
    using CanNavigateHandler = Delegate<bool(GraphNavigation)>;
    // 호스트 메뉴(OpenMenu)를 채운다.
    using FillMenuHandler = Delegate<Result<void>(ui::MenuBuilder&)>;
    // 연결 drag를 핀 밖(노드 몸통·빈 곳·연결선)에 놓았다(인자는 놓은 그래프 점과 시작 핀 목록 —
    // 처리기 안에서만 유효하다).
    using ConnectionDropHandler = Delegate<void(Vec2, Span<const GraphPinRef>)>;

    // 핀 툴팁의 글이다(빈 Text면 그 핀은 툴팁이 없다).
    using PinToolTipSource = Delegate<Text(const GraphPinRef&)>;
    // 노드 메뉴에 종류를 넣을지다(인자는 종류 이름).
    using MenuTypeFilter = Delegate<bool(Name)>;
    // 누른 키 조합으로 만들 노드의 항목이다(없으면 빈 Optional — SetNodeKeySource).
    using NodeKeySource = Delegate<Optional<nodegraph::GraphActionEntry>(const ui::KeyChord&)>;
    // 노드 메뉴에 호스트의 항목을 더한다(query는 지금 그래프와 끈 핀, 항목 목록의 끝에 더한다).
    using MenuEntrySource = Delegate<Result<void>(const nodegraph::GraphMenuQuery&,
                                                  Array<nodegraph::GraphActionEntry>&)>;
    // 붙이기 직전의 조각이다. 노드 속성을 고칠 수 있다(그래프는 아직 바뀌지 않았다).
    using PreparePasteHandler = Delegate<void(nodegraph::GraphFragment&)>;
    // 노드를 지우기 직전에 부른다(SetOnConfirmDelete). doomed는 지울 노드이고, 지금 보이는 그래프의
    // 것이다. 참이면 처리기가 묻는 중이라 캔버스는 지우지 않는다. 지우라는 답을 받으면 proceed를
    // 부른다. 거짓이면 캔버스가 바로 지운다.
    using ConfirmDeleteHandler =
        Delegate<bool(Span<const Guid> doomed, Delegate<void()>&& proceed)>;

    // shaper는 노드 레이블 셰이핑에 쓴다(null이면 노드 글자를 만들지 못해 Warning 로그다).
    GraphCanvas(Allocator& allocator, SharedPtr<ui::TextShaper> shaper) noexcept;
    ~GraphCanvas() noexcept override;

    // 보일 모델을 둔다(null이면 비운다). 보기 상태를 비우고 주 그래프를 보인다(크기가 정해지면
    // 전체 보기). 오류: 구독 실패(할당 — 모델은 비운 채다).
    Result<void> SetModel(const SharedPtr<GraphViewModel>& model) noexcept;

    // 모델의 읽기 전용이 노드를 만든 뒤 바뀌었으면 다음 배치에서 노드를 다시 만든다(핀 값 칸의
    // 켜짐). 읽기 전용은 통지 없이 바뀌므로 창이 갱신마다 부른다. 바뀌지 않았으면 하는 일이 없다.
    void SyncReadOnly() noexcept;

    const SharedPtr<GraphViewModel>& Model() const noexcept {
        return model_;
    }

    // 보일 그래프를 바꾼다(지금 보기를 저장하고 graph의 저장한 보기를 꺼낸다 — 없으면 전체 보기).
    // 오류: 모델 없음 NotReady, 읽기 오류, 문서에 graph가 없음 NotFound, 할당 실패.
    Result<void> SetGraph(Guid graph) noexcept;

    Guid Graph() const noexcept {
        return graph_;
    }

    // 보이는 그래프가 바뀔 때마다 부른다(11.4.20절 GD-V155). 바뀐 뒤에 부르므로 Graph와 View는 새
    // 값이다. 처리기는 배치 안에서도 불린다(보던 그래프가 사라졌을 때). 거기서 이 캔버스의 그래프를
    // 다시 바꾸지 않는다. 캔버스가 쥔다. GraphNavigator가 쓴다.
    void SetOnGraphSwitched(GraphSwitchedHandler&& handler) noexcept;
    // 그래프 사이를 옮기는 키와 단추의 처리기다(GD-V157): Page Up·Page Down 명령, 고른 것이 없을
    // 때의 Backspace, 마우스 엄지 단추, 빈 곳 두 번 누르기. 처리기가 없으면 그 키와 단추는 캔버스가
    // 받지 않는다. canHandle은 두 명령을 켤지 정한다(비면 언제나 켠다). 꺼진 명령의 키는 캔버스가
    // 받지 않는다. 캔버스가 쥔다. GraphNavigator가 쓴다.
    void SetOnNavigate(NavigateHandler&& handler, CanNavigateHandler&& canHandle = {}) noexcept;
    // 보던 그래프가 문서에서 사라졌으면 남은 부모로 지금 옮긴다. 다음 배치가 할 일이다. 뒤에 가려져
    // 배치하지 않는 캔버스에 부른다(GraphTabs).
    void SyncGraph() noexcept;
    // 초점이 밖에서 이 캔버스나 그 자손(핀 값 칸 등)으로 들어왔을 때 부른다. 초점 통지 안이므로
    // 화면 나무와 초점을 바꾸지 않는다. 캔버스가 쥔다. GraphTabs가 활성 캔버스를 정하는 데 쓴다.
    void SetOnFocusEntered(Delegate<void()>&& handler) noexcept;
    // 노드의 제목이 문서의 변경 없이 바뀌었을 때 부른다(핀 처리기를 바꾸거나 처리기의 답이
    // 달라졌다). 노드 제목을 캔버스 밖에 보이는 쪽이 다시 읽는다. 배치 안에서도 부르므로 거기서
    // 문서를 고치지 않는다. 캔버스가 쥔다. GraphNavigator가 쓴다.
    void SetOnPresentationChanged(Delegate<void()>&& handler) noexcept;
    // 처리기에 이동을 부탁한다. 처리기가 없거나, 모델이 없거나, 편집 중이거나, 처리기가 하지
    // 않았으면 거짓이다.
    //
    // 사용 예(도구 모음의 단추):
    //   (void)canvas->Navigate(GraphNavigation::Parent);
    bool Navigate(GraphNavigation where) noexcept;

    // 모델을 고칠 수 있어도 이 캔버스에서는 고치지 못하게 한다. 고르기와 보기 옮기기는 된다. 켜면
    // 하던 몸짓을 취소하고 메뉴를 닫는다.
    //
    // 사용 예(다른 그래프를 곁에 보이기만 할 때):
    //   canvas->SetReadOnly(true);
    void SetReadOnly(bool isReadOnly) noexcept;
    // 이 캔버스에서 고칠 수 없는가다(SetReadOnly, 읽기 전용 모델, 모델 없음).
    bool IsReadOnly() const noexcept;

    const GraphViewTransform& View() const noexcept {
        return view_;
    }

    // View가 지금 그래프의 것인지다. 그래프를 바꾼 뒤 첫 배치 전에는 앞 그래프의 보기가 남아
    // 있다. 보기를 저장하기 전에 묻는다.
    bool IsViewSettled() const noexcept {
        return viewGraph_ == graph_;
    }

    // 보기를 바꾼다(OnViewChanged를 부른다). 대기 중인 첫 전체 보기는 취소된다.
    void SetView(const GraphViewTransform& view) noexcept;

    // 지금 그래프의 노드·주석 상자 전체가 보이게 한다(UE ZoomToFit — 선택 맞춤은 NG5c). 상자가
    // 없거나 크기가 아직 0이면 바꾸지 않고 거짓이다.
    bool FitAll() noexcept;

    void SetStyle(const GraphCanvasStyle& style) noexcept;

    const GraphCanvasStyle& Style() const noexcept {
        return style_;
    }

    // 보기 변경 알림이다. 첫 전체 보기는 배치(Arrange) 안에서 알린다 — 처리기는 이 캔버스를 다시
    // 배치하지 말고 표시만 갱신한다(다른 요소의 무효화는 된다).
    void SetOnViewChanged(ViewChangedHandler&& handler) noexcept;
    // 오른쪽 클릭(drag 없이 뗌) 처리기다. 처리기가 있으면 모든 오른쪽 클릭(빈 곳·연결선·노드·핀)에
    // 내장 메뉴 대신 처리기를 부른다(호스트 대체 — GD-V60, UE OnCreateNodeOrPinMenu 대체). 노드·핀
    // 오른쪽 클릭의 선택 규칙(그 노드가 선택에 없으면 그 노드 하나)은 처리기 앞에 적용한다. 빈
    // 처리기를 넣으면 내장 메뉴로 돌아간다. 캔버스가 쥔다.
    //
    // 사용 예:
    //   canvas->SetOnContextMenu(GraphCanvas::ContextMenuHandler::CreateLambda(
    //       [](const GraphContextMenuContext& context) noexcept { ShowHostMenu(context); }));
    void SetOnContextMenu(ContextMenuHandler&& handler) noexcept;
    // 내장 노드·핀 문맥 메뉴 확장이다(GD-V60 — UE AddGraphEditorPinActionsToContextMenu·도메인
    // 노드 명령 자리). 기본 묶음마다 그 묶음 끝에서(문맥 section이 그 묶음 이름 —
    // GraphContextMenuSections), 마지막에 section 빈 값으로 한 번 부른다. 처리기 안에서 메뉴에
    // 항목· 묶음을 더한다. 빈 처리기를 넣으면 확장을 끈다. 캔버스가 쥔다(예는
    // GraphContextMenuContext).
    void SetOnExtendContextMenu(ExtendContextMenuHandler&& handler) noexcept;

    // 노드 문맥 메뉴(Docs/Design/NodeGraph 11.4.7절 GD-V59 — UE MaterialGraphNode
    // GetNodeContextMenuActions)를 graphPoint의 패널 자리에 연다. 그 노드가 선택에 없으면 그 노드
    // 하나로 선택을 바꾼다. 묶음 "Node Actions"(Break Node Link(s)·Enable/Disable Nodes)·"General"
    // (Delete)·"Organization"(NG6·NG7이 더함)과 확장이다. 읽기 전용 모델이면 편집 항목을 숨기고,
    // 남는 항목이 없으면 열지 않는다(Info, NotFound). 모델 통지·SetModel·SetGraph·닫힘에 닫힌다.
    // 노드 생성 메뉴가 열려 있으면 닫는다. 대상을 먼저 확인하고 선택을 바꾼다(실패한 열기는 선택을
    // 바꾸지 않는다). 오류: 모델·anchor 없음 NotReady(Warning), 지금 그래프에 노드가 없음
    // NotFound(Warning), 남는 항목 없음 NotFound(Info), 읽기·열기 오류(Warning).
    //
    // 사용 예(호스트 키 Shift+F10):
    //   (void)canvas->OpenNodeContextMenu(node, canvas->NodeBounds(node)->Center());
    Result<void> OpenNodeContextMenu(Guid node, Vec2 graphPoint, uint32 user = 0) noexcept;
    // 핀 문맥 메뉴(GD-V58 — UE SGraphEditorImpl 묶음 "Pin Actions")를 연다. 항목은 쓸 수 없으면
    // 숨긴다: Select All Input/Output Nodes(연결 있음)·Break All Pin Links와 Break Link To…(연결
    // 둘 이상)·Break This Link(하나)·Jump to Connection…(하나 이상)·Reset to Default Value(저장된
    // 입력 값)·Delete Orphaned Pin(고아 핀). 고아 핀은 끊기·건너뛰기·삭제만이다. 선택·닫힘·오류
    // 규칙은 OpenNodeContextMenu와 같다(그 방향의 핀이 노드 서술·고아 핀에 없으면 Warning과
    // NotFound).
    Result<void> OpenPinContextMenu(const GraphPinRef& pin, Vec2 graphPoint,
                                    uint32 user = 0) noexcept;
    // 주석 메뉴(11.4.12절 GD-V98)를 연다: Rename·Delete·Cut·Copy·Duplicate와, 노드도 골랐으면
    // 노드 메뉴의 정렬 항목이다. 주석이 선택에 없으면 그것 하나로 고른다. 닫힘·읽기 전용·오류
    // 규칙은 OpenNodeContextMenu와 같다.
    Result<void> OpenCommentContextMenu(Guid comment, Vec2 graphPoint, uint32 user = 0) noexcept;
    // 문맥 메뉴를 닫는다(열려 있지 않으면 아무것도 하지 않는다).
    void CloseContextMenu() noexcept;
    // 문맥 메뉴가 열려 있는지다.
    bool ContextMenuOpen() const noexcept;
    // 열린 문맥 메뉴 판이다(닫혀 있으면 null — 시험·진단).
    ui::MenuPanel* OpenedContextMenu() const noexcept;

    // 그래프 점 자리에 호스트의 작은 창을 연다(노드를 두 번 누르면 여는 색 선택기 등 — 11.4.7절
    // GD-V145). 메뉴와 달리 모델이 바뀌어도 닫지 않으므로 열린 채 그래프를 고칠 수 있다. 바깥 누름,
    // Esc, SetModel, SetGraph, 모델 닫힘과 ClosePopup이 닫는다. 이미 열려 있으면 닫고 연다.
    // onClosed는 닫힌 뒤 한 번 부른다(캔버스가 부서질 때와 열지 못했을 때는 부르지 않는다). 읽기
    // 전용 모델에서도 연다. 오류: content 없음 InvalidArgument, 모델·anchor 없음 NotReady, 열기
    // 오류(Warning 로그).
    //
    // 사용 예:
    //   (void)canvas->OpenPopup(canvas->NodeBounds(node)->max, picker,
    //                           Delegate<void()>::CreateLambda(
    //                               [picker]() noexcept { picker->NotifyClosed(); }));
    Result<void> OpenPopup(Vec2 graphPoint, SharedPtr<ui::Element> content,
                           Delegate<void()>&& onClosed, uint32 user = 0) noexcept;
    // 그래프 점 자리에 호스트의 메뉴를 연다. 여닫는 규칙과 오류는 OpenPopup과 같고, 항목을 고르면
    // 메뉴를 닫은 뒤 실행한다. fill은 여는 동안 한 번 부른다. 채운 항목이 없으면 열지 않는다
    // (NotFound).
    //
    // 사용 예:
    //   (void)canvas->OpenMenu(canvas->PastePoint(),
    //                          GraphCanvas::FillMenuHandler::CreateRaw(this, &Editor::FillMenu),
    //                          {});
    // cause는 메뉴를 연 입력이다. 키로 열었으면 Navigation을 준다(초점 테두리가 보인다).
    Result<void> OpenMenu(Vec2 graphPoint, FillMenuHandler&& fill, Delegate<void()>&& onClosed,
                          uint32 user = 0, ui::FocusCause cause = ui::FocusCause::Pointer) noexcept;
    // 팝업이나 호스트 메뉴를 닫는다.
    void ClosePopup() noexcept;
    bool PopupOpen() const noexcept;
    // 열린 팝업의 내용이다(닫혀 있으면 null — 시험·진단).
    ui::Element* OpenedPopup() const noexcept;

    // 문맥 메뉴 명령이다(Docs/Design/NodeGraph 11.4.7절 GD-V58·GD-V59 — 메뉴와 호스트·시험이 같이
    // 쓴다). 바뀐 것이 있으면 true(Execute 하나 — undo 하나), 할 것이 없으면 false(로그 없음),
    // 읽기 전용·닫힌 모델이면 Info와 false, 읽기·명령 실패(낡은 상태 포함)는 Warning과 false다.
    // 지금 그래프 안에서만 본다.
    //
    // nodes의 모든 간선을 끊는다(nodes 사이 간선은 한 번 — 제목 "Break Node Links").
    bool BreakNodeLinks(Span<const Guid> nodes) noexcept;
    // 선택의 AllowDisable 노드를 켜거나 끈다(이미 그 상태면 건너뜀 — 제목 "Set Node Enabled
    // State").
    bool SetSelectionEnabled(bool enabled) noexcept;
    // pin의 모든 간선을 끊는다(제목 "Break Pin Links").
    bool BreakPinLinks(const GraphPinRef& pin) noexcept;
    // pin의 간선 edge 하나를 끊는다(끝이 pin이 아니거나 이미 없으면 Warning — 제목 "Break Pin
    // Link").
    bool BreakPinLink(const GraphPinRef& pin, const nodegraph::GraphEdge& edge) noexcept;
    // 입력 pin의 저장 값을 지운다(기본값으로 — 제목 "Reset Pin Value").
    bool ResetPinValue(const GraphPinRef& pin) noexcept;
    // 고아 pin과 그 간선을 지운다(제목 "Delete Orphaned Pin").
    bool DeleteOrphanedPin(const GraphPinRef& pin) noexcept;
    // node의 고급 핀을 펼치거나 접는다(Docs/Design/NodeGraph 11.4.11절 ME0c — 화살표 줄 클릭이
    // 부른다). 배치를 복사해 showAdvanced만 바꾼 SetLayout 하나다(제목 "Show Advanced Pins"·"Hide
    // Advanced Pins" — undo 하나). 고급 화살표가 없는 노드·문서 배치가 이미 그 상태·없는 노드는
    // false(로그 없음)다. 위 명령들과 같은 규칙으로 읽기 전용·닫힌 모델은 Info, 실패는 Warning과
    // false다. 같은 상태 판정은 문서 배치로 한다(캔버스는 다음 배치에야 따라오므로 연이은 호출도
    // 빈 undo를 쌓지 않는다).
    //
    // 사용 예:
    //   (void)canvas->SetAdvancedPinsShown(node, true);
    bool SetAdvancedPinsShown(Guid node, bool shown) noexcept;
    // node의 본문을 펼치거나 접는다(11.4.17절 GD-V142 — 제목 화살표가 부른다). 규칙은
    // SetAdvancedPinsShown과 같고 collapsed를 바꾼다(제목 "Show Node Preview"·"Hide Node
    // Preview"). 본문을 가질 수 없는 노드는 false다.
    //
    // 사용 예:
    //   (void)canvas->SetNodeBodyShown(node, true);
    bool SetNodeBodyShown(Guid node, bool shown) noexcept;
    // node의 본문을 그래프가 바뀔 때마다 다시 만들게 하거나 그만둔다(11.4.17절 GD-V142 — 메뉴
    // Enable·Disable Realtime Preview). 규칙은 SetNodeBodyShown과 같고 bodyLive를 바꾼다. 켜면
    // 접힌 본문도 펼친다(undo 하나).
    //
    // 사용 예:
    //   (void)canvas->SetNodeBodyLive(node, !element->Content().bodyLive);
    bool SetNodeBodyLive(Guid node, bool live) noexcept;
    // node 하나만 선택하고 확대를 그대로 둔 채 그 노드가 패널 가운데에 오게 옮긴다(모델 변경
    // 없음 — 노드가 없으면 Warning과 false). 측정·배치 전이면 다음 배치에서 그 노드 측정 상자
    // 가운데로 옮긴다(UE DeferredMovementTargetObject — 그 사이 보기를 정하면 취소된다).
    bool JumpToNode(Guid node) noexcept;
    // 보기 북마크다(11.4.14절 GD-V120 — UE Quick Jump). 번호(0–9)마다 보기의 가운데와 배율을 지금
    // 그래프의 배치에 적고 돌아온다. 적기와 지우기는 undo 되는 편집이라 읽기 전용이면 하지 않는다
    // (Info). 가기는 배율을 있는 단계로 맞춘다(SetZoomAmount).
    //
    // 사용 예:
    //   (void)canvas->SetQuickJump(1);
    //   (void)canvas->GoToQuickJump(1);
    //
    // 거짓: 모델이 없음, 배치 전, 몸짓 중, 범위 밖 번호, 적힌 것이 없음(가기·지우기), 실행
    // 실패(Warning).
    bool SetQuickJump(uint32 number) noexcept;
    bool GoToQuickJump(uint32 number) noexcept;
    bool ClearQuickJump(uint32 number) noexcept;
    bool ClearAllQuickJumps() noexcept;
    // number번에 적힌 보기다(없으면 빈 Optional).
    Optional<nodegraph::Bookmark> QuickJump(uint32 number) const noexcept;
    // pin 너머 노드(입력이면 위쪽, 출력이면 아래쪽 — 끝까지)를 선택에 더한다(Select All
    // Input/Output Nodes — 모델 변경 없음, 더한 것이 있으면 true).
    bool SelectLinkedNodes(const GraphPinRef& pin) noexcept;

    // 오른쪽 버튼 pan 중인지다.
    bool Panning() const noexcept {
        return panning_;
    }

    // 마지막 배치의 격자선이다(진단·시험 — 패널 좌표).
    Span<const GraphGridLine> GridLines() const noexcept {
        return gridLines_.View();
    }

    // 도메인 시각 등록표다(GD-V16 — null이면 공통 기본). 노드를 다음 배치에서 전부 다시 만든다.
    void SetVisuals(const SharedPtr<const GraphVisualRegistry>& visuals) noexcept;
    // 노드 모양 값이다. 노드를 전부 다시 만든다.
    void SetNodeStyle(const GraphNodeStyle& style) noexcept;

    const GraphNodeStyle& NodeStyle() const noexcept {
        return nodeStyle_;
    }

    // 핀 표시 방식이다(UE EPinVisibility). 노드를 전부 다시 만든다.
    void SetPinVisibility(GraphPinVisibility visibility) noexcept;

    // 연결선 모양이다(Docs/Design/NodeGraph 11.4절 NG5b4 GD-V36 — 기본 Curve, Line은 핀에서 짧게
    // 수평으로 나간 뒤 직선으로 잇는 둥근 꺾은선). 그리기·hover 적중·화면 밖 판정·연결 drag
    // 미리보기 선이 같은 모양을 쓴다. 다음 배치·그리기에서 선분을 다시 만든다(hover 적중도 다음
    // 배치부터 새 모양이다).
    //
    // 사용 예:
    //   canvas->SetWireShape(GraphWireShape::Line);
    void SetWireShape(GraphWireShape shape) noexcept;

    GraphWireShape WireShape() const noexcept {
        return wireShape_;
    }

    // 핀의 보임·흐림·이름·툴팁을 정하는 편집기 처리기다(11.4.2절 개정 44 — null이면 모두 보통
    // 모양). 노드를 전부 다시 만든다. 처리기가 쓰는 재료보다 캔버스가 오래 살면 먼저 뗀다.
    //
    // 사용 예:
    //   canvas->SetPinPresenter(presenter);
    //   canvas->RefreshPinPresentation();   // 에셋 설정이 바뀐 뒤
    void SetPinPresenter(const SharedPtr<GraphPinPresenter>& presenter) noexcept;
    const SharedPtr<GraphPinPresenter>& PinPresenter() const noexcept {
        return pinPresenter_;
    }

    // 노드 본문을 주는 편집기 처리기다(11.4.17절 — null이면 본문도 접는 화살표도 없다). 노드를
    // 전부 다시 만든다. 처리기가 쓰는 재료보다 캔버스가 오래 살면 먼저 뗀다.
    //
    // 사용 예:
    //   canvas->SetNodeBodySource(previews);
    void SetNodeBodySource(const SharedPtr<GraphNodeBodySource>& source) noexcept;
    // 노드에 단추를 두는 편집기 처리기다(11.4.18절 — null이면 단추도 없다). 노드를 전부 다시 만들고
    // 열린 단추 메뉴를 닫는다. 처리기가 쓰는 재료보다 캔버스가 오래 살면 먼저 뗀다.
    //
    // 사용 예:
    //   canvas->SetNodeControls(controls);
    void SetNodeControls(const SharedPtr<GraphNodeControls>& controls) noexcept;
    // 핀 안의 성분을 노드 안에서 잇는 편집기 처리기다(11.4.19절 — null이면 안쪽 핀도 없다). 노드를
    // 전부 다시 만든다. 처리기가 쓰는 재료보다 캔버스가 오래 살면 먼저 뗀다.
    //
    // 사용 예:
    //   canvas->SetNodeInnerPins(innerPins);
    void SetNodeInnerPins(const SharedPtr<GraphNodeInnerPins>& innerPins) noexcept;
    // 눈 단추를 누를 때의 처리기다(11.4.17절 GD-V144 — UE OnTogglePreviewClicked). 처리기가 있으면
    // 본문을 가질 수 있는 노드의 제목에 단추가 생긴다. 무엇을 보일지와 다시 누르면 멈출지는
    // 처리기가 정하고, 결과는 SetPreviewedNode로 알린다. 문서를 바꾸지 않으므로 읽기 전용
    // 그래프에서도 부른다. 캔버스가 쥔다. 빈 처리기를 주면 단추를 없앤다.
    //
    // 사용 예:
    //   canvas->SetOnPreviewNode(GraphCanvas::PreviewNodeHandler::CreateLambda(
    //       [this](Guid node) noexcept { viewing_.Toggle(node); }));
    void SetOnPreviewNode(PreviewNodeHandler&& handler) noexcept;
    // 편집기가 지금 미리보기로 보이는 노드다(없으면 0). 그 노드의 제목이 강조색이 된다. 이 그래프에
    // 없는 노드여도 된다. 노드가 사라져도 기억한다.
    void SetPreviewedNode(Guid node) noexcept;

    Guid PreviewedNode() const noexcept {
        return previewedNode_;
    }

    // 노드와 주석을 흐리게 그린다(Docs/Design/MaterialEditor 13.3절 MED60 — UE
    // SetNodeUnrelated). 앞에 흐리던 것은 목록에 없으면 또렷해진다. 한쪽 끝이라도 흐린 노드인
    // 연결선은 GraphInactiveWireColor다. 고르고 옮기고 잇는 일은 그대로 된다. 지금 그래프에 없는
    // id여도 되고, 노드를 다시 만들어도 기억한다. 오류: 할당 실패(그림은 그대로다).
    //
    // 사용 예:
    //   (void)canvas->SetFadedItems(unrelated.View(), comments.View());
    //   (void)canvas->SetFadedItems({}, {});   // 모두 또렷하게
    Result<void> SetFadedItems(Span<const Guid> nodes, Span<const Guid> comments) noexcept;

    // 노드나 주석이 흐린지다.
    bool IsFaded(Guid item) const noexcept {
        return fadedItems_.Contains(item);
    }

    // 노드를 비활성 노드처럼 그린다(Docs/Design/MaterialEditor 14.3절 MED89 — UE
    // SetForceDisplayAsDisabled). "Disabled" 띠는 없고, 닿은 연결선은 GraphInactiveWireColor다.
    // 앞에 받은 것은 목록에 없으면 되돌린다. 고르고 옮기고 잇는 일은 그대로 된다. 지금 그래프에
    // 없는 id여도 되고, 모델을 바꿀 때까지 기억한다. 오류: 할당 실패(그림은 그대로다).
    //
    // 사용 예:
    //   (void)canvas->SetUnusedNodes(unused.View());
    //   (void)canvas->SetUnusedNodes({});   // 모두 보통으로
    Result<void> SetUnusedNodes(Span<const Guid> nodes) noexcept;

    bool IsUnused(Guid node) const noexcept {
        return unusedNodes_.Contains(node);
    }

    const SharedPtr<GraphNodeBodySource>& NodeBodySource() const noexcept {
        return bodySource_;
    }

    // 노드를 그리는 모양 등록부다(SetVisuals로 준 것, 없으면 기본). 화면과 같은 노드 내용이 필요한
    // 도구(찾기)가 쓴다. 다음 SetVisuals까지 유효하다.
    const GraphVisualRegistry& Visuals() const noexcept;
    // 처리기의 바깥 상태가 바뀌었을 수 있다. 다음 배치에서 처리기에 묻고, 바뀌었을 때만 노드를
    // 다시 채운다.
    void RefreshPinPresentation() noexcept;

    // 새 노드의 속성을 문서에 넣기 전에 고치는 호스트 처리기다(Docs/Design/NodeGraph 11.4.13절
    // GD-V109). 액션 메뉴에서 종류를 골라 만들 때 부른다(붙여넣기·복제는 부르지 않는다). 처리기
    // 안에서 이 캔버스와 그래프를 바꾸지 않는다. 처리기가 쓰는 재료보다 캔버스가 오래 살면 먼저
    // 비운다.
    //
    // 사용 예:
    //   canvas->SetNodePrepare(nodegraph::GraphNodePrepare::CreateLambda(
    //       [assets](const nodegraph::GraphNodePrepareArgs& args,
    //                Array<uint8>& properties) noexcept {
    //           return assets->FillNew(args, properties);
    //       }));
    void SetNodePrepare(nodegraph::GraphNodePrepare&& handler) noexcept {
        prepareNode_ = Move(handler);
    }

    // 핀 툴팁의 글을 주는 쪽이다(Docs/Design/AudioSystem 3.60b.5절). 없거나 빈 글이면 핀
    // 처리기(SetPinPresenter)의 글을 쓴다.
    // 포인터가 다른 핀으로 가면 툴팁을 닫고 지연부터 다시 센다. 캔버스가 쥔다.
    //
    // 사용 예:
    //   canvas->SetPinToolTipSource(GraphCanvas::PinToolTipSource::CreateLambda(
    //       [this](const GraphPinRef& pin) noexcept { return DescribePin(pin); }));
    void SetPinToolTipSource(PinToolTipSource&& source) noexcept;
    // 떠 있는 핀 툴팁의 글을 다시 묻는다. 글이 자주 바뀌는 쪽(재생 중인 값)이 부른다. 툴팁은 닫히지
    // 않는다. 핀에 들어갈 때 비었던 글이 생겼으면 그때부터 툴팁을 단다.
    void RefreshPinToolTip() noexcept;
    // 연결선의 세기를 주는 쪽이다(GraphWireActivity.h). 빈 처리기를 주면 평소 모양이다. 캔버스가
    // 쥔다. 세기가 바뀌면 RefreshWireActivity를 부른다.
    void SetWireActivitySource(GraphWireActivitySource&& source) noexcept;
    void RefreshWireActivity() noexcept;
    // 도는 그래프의 상태를 노드에 보이는 처리기다(11.4.24절 GD-V178). null이면 모든 노드가 평소
    // 모양이다. 처리기가 쓰는 재료보다 캔버스가 오래 살면 먼저 뗀다. 문서는 바뀌지 않는다.
    void SetNodeActivitySource(const SharedPtr<GraphNodeActivitySource>& source) noexcept;
    // 지금 그래프의 모든 노드에 상태를 다시 묻는다. 값이 바뀐 프레임마다 부른다. 노드의 크기는 다시
    // 재지 않는다. 처리기가 없으면 할 일이 없다.
    //
    // 사용 예:
    //   running->Read(trace);
    //   canvas->RefreshNodeActivity();
    //   canvas->RefreshWireActivity();
    void RefreshNodeActivity() noexcept;
    // node의 지금 상태다(값은 0에서 1로 잘랐다). 없는 노드면 None이다.
    GraphNodeActivity NodeActivity(Guid node) const noexcept;
    // 활동의 글의 층이다(시험·진단).
    const GraphCaptionLayer* CaptionLayer() const noexcept;

    // 노드 안의 실행 칸을 주는 처리기다(11.4.24절 GD-V182). null이면 모든 노드가 처음 크기로
    // 돌아간다. 처리기가 쓰는 재료보다 캔버스가 오래 살면 먼저 뗀다.
    void SetNodeLiveContentSource(const SharedPtr<GraphNodeLiveContentSource>& source) noexcept;
    // 지금 그래프의 모든 노드에 실행 칸의 크기를 다시 묻고, 달라진 노드만 다시 채운다. 대상을
    // 고르거나 없앨 때 부른다.
    void RefreshNodeLiveContent() noexcept;

    // 노드의 왼쪽 위 모서리에 누를 수 있는 작은 표시를 다는 처리기다(11.4.25절 GD-V184). null이면
    // 표시가 없다. 처리기가 쓰는 재료보다 캔버스가 오래 살면 먼저 뗀다. 문서는 바뀌지 않는다.
    void SetNodeMarkSource(const SharedPtr<GraphNodeMarkSource>& source) noexcept;
    // 화면 둘레의 노드에 표시를 다시 묻는다(다음 배치에서). 표시가 바뀐 때만 부른다. 새로 보이는
    // 노드에는 부르지 않아도 묻는다.
    void RefreshNodeMarks() noexcept;
    // 마지막 배치에서 놓인 node의 표시 상자(패널 좌표)다. 표시가 없거나, 화면 둘레에 없거나, 다른
    // 노드가 가렸으면 비었다.
    Optional<Box2<float>> NodeMarkBounds(Guid node) const noexcept;

    // 마지막 배치에서 화면 안에 있는 연결선을 edges 끝에 더한다. 오류: 할당 실패.
    Result<void> CollectVisibleWires(Array<nodegraph::GraphEdge>& edges) const noexcept;

    // 도메인 진단 표지를 바꾼다(GD-V19). 띠는 그 노드의 가장 심한 진단을 따르고, 툴팁은 글을 받은
    // 순서로 한 줄씩 모두 적는다(심한 것을 앞에 주면 먼저 보인다). 노드가 없는 진단과 Info는
    // 버린다. 표지가 바뀐 노드만 다시 채운다. 하위 그래프 노드의 진단은 그 그래프의 주인 노드와 그
    // 위의 주인 노드마다 제목 줄에 작은 그림으로도 보인다(GD-V159 — 다음 배치에서 정한다). 오류:
    // 할당 실패(표지는 그대로다).
    //
    // 사용 예:
    //   (void)canvas->SetDiagnostics(validator.Diagnostics().View());
    Result<void> SetDiagnostics(Span<const nodegraph::GraphDiagnostic> diagnostics) noexcept;

    // 패널 좌표 점의 적중이다(위에 그린 노드부터 — 핀 위젯 상자는 MediumDetail 이상). 배치 전이면
    // 없음이다.
    GraphHit HitTestGraph(Vec2 panelPoint) const noexcept;
    // 화살표의 끝을 빼고 적중을 찾는다(메뉴와 놓기처럼 다시 잇지 않는 조작 — GD-V173).
    GraphHit HitTestItems(Vec2 panelPoint) const noexcept;
    // 핀의 연결선 끝점이다(패널 좌표 — 패널 밖 노드도 있다). 노드·핀이 없거나 측정 전이면 비었다.
    Optional<Vec2> PinEndpoint(const GraphPinRef& pin) const noexcept;
    // 노드의 측정 상자다(그래프 좌표, 말풍선 제외). 노드가 없거나 측정 전이면 비었다.
    Optional<Box2<float>> NodeBounds(Guid node) const noexcept;

    // capture 없는 이동으로 기억한 hover 핀이다(강조용 — 몸짓은 NG5c–NG5d).
    const Optional<GraphPinRef>& HoveredPin() const noexcept {
        return hoveredPin_;
    }

    // Shift+클릭으로 표시한 핀이다(11.4.15절 GD-V129 — 다른 핀을 Shift+클릭하면 둘을 잇는다).
    const Optional<GraphPinRef>& MarkedPin() const noexcept {
        return markedPin_;
    }

    // 지금 그리는 자르기 선이다(패널 좌표 — 11.4.15절 GD-V128). 자르는 중이 아니거나, 아직 문턱
    // 안이거나, Alt를 뗀 동안이면 비었다.
    Optional<GraphSliceLine> SliceLine() const noexcept;
    // 자르기 선에 걸린 연결선 수다(마지막 배치 — 시험·진단).
    usize SlicedWireCount() const noexcept;

    // hover 연결선이다(노드 밖 연결선 위 — NG5b2).
    const Optional<nodegraph::GraphEdge>& HoveredWire() const noexcept {
        return hoveredWire_;
    }

    // hover 노드다(capture 없는 이동이 노드나 그 핀에 닿음 — hover 테두리, Docs/Design/NodeGraph
    // 11.4.10절). 왼쪽 몸짓 중에는 바뀌지 않는다.
    const Optional<Guid>& HoveredNode() const noexcept {
        return hoveredNode_;
    }

    // 선택 집합이다(선택한 순서 — 화면의 지금 그래프 노드만).
    const OrderedSet<Guid>& Selection() const noexcept {
        return selection_;
    }

    // node가 선택돼 있는지다(marquee 미리보기는 보지 않는다).
    bool IsSelected(Guid node) const noexcept {
        return selection_.Contains(node);
    }

    // 선택을 nodes로 바꾼다(지금 그래프에 없는 id는 버린다 — 순서는 nodes 순서, 첫 배치 전에도
    // 된다). 모델 읽기·할당 실패는 Warning 로그와 함께 선택을 그대로 둔다.
    //
    // 사용 예:
    //   const Guid found[] = {node};
    //   canvas->SetSelection(found);
    void SetSelection(Span<const Guid> nodes) noexcept;
    // 노드와 주석을 함께 고른다(SetSelection(nodes)는 주석 선택을 비운다). 규칙은 같다.
    //
    // 사용 예(붙여넣은 것을 고르기):
    //   canvas->SetSelection(pastedNodes.View(), pastedComments.View());
    void SetSelection(Span<const Guid> nodes, Span<const Guid> comments) noexcept;
    // 노드 선택만 바꾸고 고른 주석은 둔다. 규칙은 SetSelection과 같다.
    void SelectNodesKeepingComments(Span<const Guid> nodes) noexcept;
    // 왼쪽 버튼 몸짓 중이거나 모델의 bracket이 열려 있는지다. 이때는 선택과 문서를 바꾸지 않는다.
    bool EditBusy() const noexcept;
    // 고른 주석이다(11.4.12절 GD-V89). Selection은 노드만 담는다. 바뀌면 같은 처리기
    // (SetOnSelectionChanged)가 한 번 알린다.
    const OrderedSet<Guid>& SelectedComments() const noexcept {
        return commentSelection_;
    }

    bool IsCommentSelected(Guid comment) const noexcept {
        return commentSelection_.Contains(comment);
    }

    // 선택을 비운다(바뀔 때만 알린다). SetModel·SetGraph도 부른다.
    void ClearSelection() noexcept;
    // 지금 화면의 그래프 노드와 주석 전부를 그래프 순서로 선택한다(UE SelectAllNodes — 바뀔 때만
    // 알린다). 할당 실패는 Warning 로그와 함께 선택을 그대로 둔다.
    void SelectAll() noexcept;
    // 선택 노드 가운데 지울 수 있는 것(등록 종류는 CanDelete, 자리 노드는 지운다)을 명령 하나로
    // 지운다(제목 Delete Node·Delete Nodes — undo 하나). 고른 주석도 함께 지우고 그 안의 노드는
    // 남긴다(주석만이면 제목 Delete Comment·Delete Comments). 지울 것이 없으면 빈 성공이다. 오류:
    // 모델 없음 Failed·NotReady, 모델 거부(읽기 전용·Busy 등)는 그 결과다.
    GraphEditResult DeleteSelection() noexcept;
    // DeleteSelection과 같은 노드를 지우고 그 노드를 지나던 연결의 바깥 끝끼리 다시 잇는다(11.4.8절
    // GD-V75 — UE Delete and Reconnect, Shift+Delete). 통과 핀은 schema FindPassThroughPins(재경유·
    // Flow 한 쌍)이고 schema 판정 Make인 쌍만 잇는다(NodeGraphTools
    // BuildDeleteAndReconnectCommands). 지우기와 다시 잇기는 명령 하나다(제목 "Delete and
    // Reconnect" — undo 하나). 잇지 못한 쌍은 편집이 된 뒤 진단마다 Info다. 통과 핀 노드가 없어도
    // 지우기는 한다. 반환·오류는 DeleteSelection과 같고, 읽기 전용(Info)·몸짓 중이면 사본 계산 전에
    // Rejected(ReadOnly·Busy — 모델과 같은 모양), 다시 잇기 계산 실패는 Failed와 그 오류(Warning),
    // 모델 거부는 그 결과(Warning)다.
    GraphEditResult DeleteSelectionAndReconnect() noexcept;
    // 고른 노드와 주석이 보이게 한다(선택이 없으면 FitAll — UE ZoomToFit(bOnlySelection)).
    // 상자가 없거나 크기가 0이면 거짓이다.
    bool FitSelection() noexcept;
    // graph로 옮겨 nodes를 고르고 보이게 한다(UE FEditor::JumpToNodes). 하나면 가운데에 두고
    // (JumpToNode), 여럿이면 모두 보이게 맞춘다. 배치 전이면 다음 배치에서 맞춘다. 거짓: nodes가
    // 비었음, 모델·그래프가 없음(Warning 로그).
    //
    // 사용 예(변수의 노드를 모두 보인다):
    //   (void)canvas->ShowNodes(graph, nodes.View());
    bool ShowNodes(Guid graph, Span<const Guid> nodes) noexcept;
    // graph로 옮겨 주석을 고르고 상자를 가운데에 둔다(배율은 그대로, 배치 전이면 다음 배치에서).
    // 거짓: 모델·그래프·주석이 없음(Warning 로그).
    //
    // 사용 예(찾은 주석으로 간다):
    //   (void)canvas->ShowComment(item.graph, item.id);
    bool ShowComment(Guid graph, Guid comment) noexcept;
    // 선택 노드를 graphDelta만큼 옮긴다(명령 하나, 제목 Nudge Node — UE 방향키). 선택이 없으면 빈
    // 성공이다. 오류는 DeleteSelection과 같다.
    GraphEditResult NudgeSelection(Vec2 graphDelta) noexcept;
    // 진행 중인 왼쪽 몸짓을 취소한다(Esc와 같다 — 노드 drag는 원래 자리로, marquee는 선택 그대로,
    // 연결 drag는 잇지 않고, 연결 옮기기는 누를 때 끊은 연결을 되돌린다). 몸짓이 없으면 거짓이다.
    // capture는 버튼을 뗄 때 놓는다.
    bool CancelInteraction() noexcept;

    // 노드 정리 명령이다(Docs/Design/NodeGraph 11.4.9절 NG6a GD-V82–GD-V87 — UE Align·Distribute·
    // Stack·Straighten Connection(s), Auto Arrange는 개선). 위치는 측정한 노드 상자로 계산하고,
    // 바뀐 노드만 배치(SetLayout — 나머지 배치 필드는 그대로)를 명령 하나로 바꾼다(제목은 명령 이름
    // — undo 하나). 바뀌는 것이 없으면 실행하지 않고 빈 성공이다.
    //
    // 공통 반환: 모델 없음 Failed·NotReady, 읽기 전용(Info)·몸짓 중이면 Rejected(ReadOnly·
    // DependencyFailed 또는 Busy·Busy — DeleteSelectionAndReconnect와 같은 모양), 측정 전 노드는
    // Warning과 Failed·NotReady, 계산 실패는 Warning과 Failed, 모델 거부는 그 결과(Warning)다.
    //
    // 사용 예(툴바 버튼):
    //   (void)canvas->AutoArrange();
    //
    // 선택 노드를 맞춘다(선택 둘 이상 — UE FAlignmentHelper). cardinal이 선택에 있으면 그 노드가
    // 기준이다(노드 메뉴를 연 노드 — 없거나 선택 밖이면 최솟값·최댓값·평균).
    GraphEditResult AlignSelection(nodegraph::GraphAlignment alignment,
                                   Optional<Guid> cardinal = {}) noexcept;
    // 선택 노드를 고른 간격으로 분배한다(선택 셋 이상 — 끝 둘은 그대로).
    GraphEditResult DistributeSelection(nodegraph::GraphAxis axis) noexcept;
    // 선택 노드를 격자 간격으로 붙여 쌓는다(선택 둘 이상 — 세로 GraphSnapGridSize, 가로 그 두 배).
    GraphEditResult StackSelection(nodegraph::GraphAxis axis) noexcept;
    // 선택 노드 사이 연결을 곧게 편다. 그런 연결이 없으면 마우스 아래 핀(재경유 제외)의 연결이
    // 정확히 하나일 때 그 연결을 편다(핀 주인은 그대로, 상대가 움직인다).
    GraphEditResult StraightenConnections() noexcept;
    // pin의 연결을 곧게 편다(link가 있으면 그 연결만 — pin에 닿지 않으면 Warning과 Failed·
    // InvalidArgument). pin 주인은 그대로이고 상대가 움직인다(핀 메뉴 "Straighten Connection...").
    GraphEditResult StraightenPinConnections(const GraphPinRef& pin,
                                             Optional<nodegraph::GraphEdge> link = {}) noexcept;
    // 선택 노드(둘 이상), 선택이 없으면 그래프의 모든 노드를 연결 흐름 따라 층으로 다시 놓는다
    // (NodeGraphTools ComputeAutoLayout — 제목 "Auto Arrange"). 선택이 하나거나 그래프가 비면 빈
    // 성공이다. 대상 밖 노드는 그대로다.
    GraphEditResult AutoArrange() noexcept;
    // 선택에서 출력(Downstream) 또는 입력(Upstream) 연결을 끝까지 따라간 노드를 선택에 더한다(UE
    // SelectDownstreamNodes — 모델 변경 없음, 읽기 전용에서도 된다). 더한 것이 있으면 true(선택
    // 알림 한 번)다.
    bool SelectDownstreamNodes() noexcept;
    bool SelectUpstreamNodes() noexcept;
    // 정리 명령 켜짐이다(명령 목록 canExecute·메뉴 항목과 같다).
    bool CanAlignSelection() const noexcept;
    bool CanDistributeSelection() const noexcept;
    bool CanStackSelection() const noexcept;
    bool CanStraightenConnections() const noexcept;
    bool CanAutoArrange() const noexcept;
    bool CanSelectConnectedNodes() const noexcept;

    // 접기와 펼치기다(Docs/Design/NodeGraph 11.4.27절 — UE OnCollapseNodes, OnExpandNodes).
    //
    // 고른 노드와 주석을 새 하위 그래프로 옮기고 그 자리에 접힌 노드 하나를 둔다(제목 "Collapse
    // Nodes", undo 하나). 접을 수 없는 노드(nodegraph::CanCollapseGraphNode)는 빼고 접는다.
    // 성공하면 접힌 노드를 고른다. 접을 것이 없으면 빈 성공이다.
    //
    // 사용 예:
    //   canvas->SetSelection(nodes);
    //   if (canvas->CanCollapseSelection()) { (void)canvas->CollapseSelection(); }
    GraphEditResult CollapseSelection() noexcept;
    // 고른 접힌 노드마다 안의 노드와 주석을 이 그래프로 옮기고 그 노드를 지운다(제목 "Expand Node",
    // undo 하나). 그 밖에 고른 것은 그대로다. 성공하면 나온 것들을 고른다.
    GraphEditResult ExpandSelection() noexcept;
    bool CanCollapseSelection() const noexcept;
    bool CanExpandSelection() const noexcept;

    // 편집 명령 목록 둘을 다시 만든다(Docs/Design/NodeGraph 11.4.8절 GD-V61·GD-V72): generic 셋
    // (셸 Strata.Generic — EditorFramework GenericCommandIds)에 Undo·Redo·Delete·Duplicate·Cut·
    // Copy·Paste·Select All을, graphEditor 셋(Strata.GraphEditor — GraphEditorCommandIds)에 Delete
    // and Reconnect를 매핑한다. 키 초점이 캔버스(하위 값 편집기가 아님)일 때 OnKeyEvent가
    // GraphEditor 목록, Generic 목록 차례로 묻고, 꺼진 명령은 키를 위로 넘긴다. 다만 몸짓·bracket
    // 중의 Undo·Redo는 받아서 버린다(Info — 창 목록의 다른 문서 Undo로 넘기지 않는다).
    //
    // 인자: generic이나 bindings가 null이면 두 목록을 모두 지운다(편집 키를 받지 않는다 — 같은
    // 동작은 아래 공개 함수). graphEditor만 null이면 Generic 목록만 만들고 Info를 남긴다. 셋과
    // bindings는 캔버스보다 오래 살거나 다시 부를 때까지 산다. 오류: 셋에 없는 명령은 그 명령만
    // 빼고 Warning(성공), 할당 실패는 목록을 지우고 그 오류다.
    //
    // 사용 예(패널):
    //   const ui::CommandSet* generic = context.commands->FindSet(GenericCommandSetName);
    //   const ui::CommandSet* graph = context.commands->FindSet(GraphEditorCommandSetName);
    //   (void)canvas->SetCommands(generic, graph, &context.commands->Bindings());
    Result<void> SetCommands(const ui::CommandSet* generic, const ui::CommandSet* graphEditor,
                             const ui::BindingManager* bindings) noexcept;
    // Generic 범위 명령 목록이다(없으면 null). 호스트 메뉴가 같은 목록으로 항목을
    // 만든다(CommandMenuAction). 다음 SetCommands까지 유효하다.
    const ui::CommandList* Commands() const noexcept {
        return commands_.Get();
    }

    // GraphEditor 범위 명령 목록이다(없으면 null — 수명은 Commands와 같다).
    const ui::CommandList* GraphEditorCommands() const noexcept {
        return graphEditorCommands_.Get();
    }

    // 같은 GraphEditor 목록의 공유 포인터다(없으면 비었다). 호스트가 메뉴·툴바 채우기 문맥에 단다
    // (Docs/Design/MaterialEditor 5.8절 ME1c2 세부 4 — AssetEditorContent::elementCommands). 다음
    // SetCommands가 새 목록을 만들면 쥔 쪽은 옛 목록을 쥔다(옛 목록 명령은 이 캔버스를 부르므로
    // 캔버스보다 오래 쥐지 않는다).
    const SharedPtr<ui::CommandList>& GraphEditorCommandList() const noexcept {
        return graphEditorCommands_;
    }

    // 복사·붙여넣기 문맥을 둔다(GD-V62 — 값으로 쥔다, 수명은 GraphCanvasClipboard). text가 null이면
    // Info 로그를 남기고 Copy·Cut·Paste·Duplicate가 꺼진다.
    void SetClipboard(const GraphCanvasClipboard& clipboard) noexcept;

    const GraphCanvasClipboard& Clipboard() const noexcept {
        return clipboard_;
    }

    // 편집 명령이다(GD-V63–GD-V68 — 키·메뉴·호스트·시험이 같이 쓴다). 바뀐 것(문서 또는 클립보드)이
    // 있으면 true, 할 것이 없으면 false(로그 없음), 읽기 전용·닫힌 모델·클립보드 문맥 없음·조각이
    // 아닌 글은 Info와 false, 읽기·쓰기·명령 실패는 Warning과 false다.
    //
    // 선택의 복제할 수 있는 노드(CanDuplicate 거짓인 등록 종류는 뺀다)를 조각 JSON으로 클립보드에
    // 쓴다(모델은 그대로 — 읽기 전용이어도 된다).
    bool CopySelection() noexcept;
    // Copy 뒤 복제할 수 있고 지울 수 있는 선택 노드만 지운다(제목 "Cut" — undo 하나). 남은 노드는
    // 선택에 남는다.
    bool CutSelection() noexcept;
    // 클립보드 조각을 PastePoint에 붙인다(제목 "Paste" — undo 하나, 붙인 노드만 선택). 조각 노드
    // 위치 평균이 그 점에 오게 옮기고 옮김 양을 격자(GraphSnapGridSize)에 맞춘다. 뺀 노드·간선은
    // 진단마다 Warning이다. 다른 도메인 조각은 Info와 false다.
    bool PasteClipboard() noexcept;
    // PasteClipboard와 같고 붙이는 자리만 graphPoint(그래프 좌표)다(호스트·시험).
    bool PasteClipboardAt(Vec2 graphPoint) noexcept;
    // Copy(클립보드를 덮는다) 뒤 그 조각을 PastePoint에 붙인다(제목 "Duplicate").
    bool DuplicateSelection() noexcept;
    // 주석 상자를 만든다(11.4.12절 GD-V92 — UE Create Comment, C). 고른 노드·주석이 있으면 모두
    // 감싸고, 없으면 graphPoint(CreateComment는 PastePoint)에 기본 크기로 둔다. 명령 하나(제목
    // "Create Comment")이고 만든 주석만 고른 뒤 이름 고치기를 연다. 거짓: 읽기 전용·모델
    // 없음(Info), 몸짓 중, 명령 만들기·실행 실패(Warning).
    //
    // 사용 예(도구 막대 단추):
    //   if (canvas->CanCreateComment()) { (void)canvas->CreateComment(); }
    bool CreateComment() noexcept;
    bool CreateCommentAt(Vec2 graphPoint, uint32 user = 0) noexcept;
    bool CanCreateComment() const noexcept;
    // 주석의 이름을 고친다(GD-V95 — UE는 제목 두 번 누르기, 우리는 F2도). 제목 자리에 여러 줄 글
    // 칸을 열고 user의 초점을 준 뒤 글 전체를 고른다. Enter와 초점 잃음이 확정(명령 하나, 제목
    // "Rename Comment" — 글이 같으면 없다), Shift+Enter가 새 줄, Esc가 취소다. 그래프나 모델을
    // 바꾸면 확정하고, 주석이 사라지거나 모델이 닫히면 버린다. 거짓: 고칠 수 없음(읽기 전용은
    // Info, 몸짓 중), 주석이 없음·칸을 열지 못함(Warning).
    //
    // 사용 예(목록 패널의 Rename):
    //   (void)canvas->RenameComment(comment);
    bool RenameComment(Guid comment, uint32 user = 0) noexcept;
    // 고른 주석 하나의 이름을 고친다. CanRenameComment는 노드 없이 주석 하나만 골랐고 고칠 수
    // 있는지다.
    bool RenameSelectedComment() noexcept;
    bool CanRenameComment() const noexcept;
    // 이름을 고치는 중인 주석과 그 글 칸이다(아니면 0·null — 시험·진단).
    Guid RenamingComment() const noexcept {
        return renameComment_;
    }

    ui::EditableTextBox* CommentRenameBox() const noexcept;
    // 노드의 이름을 고친다(11.4.21절). 제목 글자 자리에 한 줄 글 칸을 열고 user의 초점을 준 뒤 글
    // 전체를 고른다. 이름과 그 규칙은 도메인이 정한다(GraphSchema::ReadNodeName, BuildNodeRename).
    // 규칙에 어긋나는 글은 까닭을 칸에 보인다. Enter가 확정(제목 "Rename Node" — 이름을 가리키는
    // 노드까지 undo 하나)이고, 어긋나면 계속 고친다. 초점 잃음은 바른 이름만 넣고, Esc는 버린다.
    // 그래프나 모델을 바꾸면 초점 잃음과 같고, 노드가 사라지거나 문서를 다시 읽거나 모델이 닫히면
    // 버린다. 주석과 노드 가운데 하나만 고친다. 거짓: 고칠 수 없음·고칠 이름이 없는 종류(Info),
    // 몸짓 중, 노드가 없음·칸을 열지 못함(Warning).
    //
    // 화면에서는 F2, 노드 메뉴, 혼자 고른 노드의 제목 글자를 다시 누르기로 연다. 메뉴·팔레트·키와
    // 클릭으로 만든 노드에서는 저절로 열린다.
    //
    // 사용 예(목록 패널의 Rename):
    //   if (canvas->CanRenameNode(node)) { (void)canvas->RenameNode(node); }
    bool RenameNode(Guid node, uint32 user = 0) noexcept;
    bool CanRenameNode(Guid node) const noexcept;
    // 고른 것 하나의 이름을 고친다(F2 — 노드나 주석).
    bool RenameSelection() noexcept;
    bool CanRenameSelection() const noexcept;
    // 이름을 고치는 중인 노드와 그 글 칸이다(아니면 0·null — 시험·진단).
    Guid RenamingNode() const noexcept {
        return renameNode_;
    }

    ui::EditableTextBox* NodeRenameBox() const noexcept;
    // 화면의 주석 수와 상자·제목 띠다(그래프 좌표 — 화면에 없으면 비었다, 시험·진단). 제목 띠
    // 높이는 측정한 뒤의 값이다.
    usize CommentElementCount() const noexcept;
    Optional<Box2<float>> CommentBounds(Guid comment) const noexcept;
    Optional<Box2<float>> CommentTitleBounds(Guid comment) const noexcept;
    // 화면의 주석이 고른 테두리로 보이는지다(marquee 중에는 미리보기 — 시험·진단).
    bool CommentShownSelected(Guid comment) const noexcept;
    // 보이는 말풍선의 화면 크기다(축소하지 않았거나 꺼져 있으면 0 — 시험·진단).
    Vec2 CommentBubbleSize(Guid comment) const noexcept;
    // 모델 Undo·Redo다(몸짓·bracket 중이면 할 것 없음, 읽기 전용이면 Info와 false).
    bool UndoEdit() noexcept;
    bool RedoEdit() noexcept;

    // 편집 명령 켜짐이다(명령 목록 canExecute·메뉴 항목과 같다 — 읽기 전용·몸짓 중·다른 쪽
    // bracket이 열려 있으면 Copy만 켜질 수 있다). Paste는 클립보드 글에 조각
    // 표지("rocks.graph-fragment")가 있는지만 본다.
    bool CanCopySelection() const noexcept;
    // graph의 노드 하나를 클립보드에 쓴다(선택과 보고 있는 그래프는 그대로다 — 노드 목록 패널의
    // Copy). 거짓: 문맥·모델이 없음, 복제할 수 없는 노드, 쓰기 실패(로그).
    bool CopyNode(Guid graph, Guid node) noexcept;
    // 붙이기·복제가 조각을 넣기 직전에 부를 처리기다. 이름이 겹치면 안 되는 노드의 이름을 바꿀 때
    // 쓴다. 캔버스가 쥔다.
    //
    // 사용 예:
    //   canvas->SetOnPreparePaste(GraphCanvas::PreparePasteHandler::CreateLambda(
    //       [this](nodegraph::GraphFragment& fragment) noexcept { RenameOutputs(fragment); }));
    void SetOnPreparePaste(PreparePasteHandler&& handler) noexcept;
    // 사용자가 노드를 지울 때(Delete, Cut, Delete and Reconnect, 노드를 눌러 지우기) 먼저 부를
    // 처리기다. 지우면 다른 에셋의 연결까지 잃는 노드를 물을 때 쓴다. 지울 노드가 없거나 고칠 수
    // 없는 그래프면 부르지 않는다. Cut은 클립보드에 쓴 뒤에 부르므로, 지우지 않아도 복사는
    // 된다(UE). proceed는 캔버스가 사는 동안에만 부른다. 캔버스가 처리기를 쥔다.
    //
    // 사용 예:
    //   canvas->SetOnConfirmDelete(GraphCanvas::ConfirmDeleteHandler::CreateLambda(
    //       [this](Span<const Guid> doomed, Delegate<void()>&& proceed) noexcept {
    //           return HasOutput(doomed) && Ask(Move(proceed));
    //       }));
    void SetOnConfirmDelete(ConfirmDeleteHandler&& handler) noexcept;
    // 그래프 오른쪽 아래에 크고 흐리게 쓰는 글이다(UE FGraphAppearanceInfo::CornerText — 무엇의
    // 그래프인지 알린다). 노드 위에 그리고 누름은 받지 않는다. 빈 글이면 없앤다. 글자를 만들지
    // 못하면 Warning이고 글이 없는 채다.
    //
    // 사용 예:
    //   canvas->SetCornerText(Text(FunctionCornerText));
    void SetCornerText(const Text& text) noexcept;
    // 지금 글의 레이블이다(없으면 null — 시험·진단).
    const ui::TextLabel* CornerLabel() const noexcept;
    // 그래프 왼쪽 위에 뜨는 경고다. 보이는 것이 문서와 다를 때처럼, 그래프를 보는 동안 알아야 하는
    // 것을 적는다. 노드 위에 그리고 누름은 받지 않는다. 빈 글이면 없앤다. 만들지 못하면 Warning이고
    // 알림이 없는 채다.
    //
    // 사용 예:
    //   canvas->SetNotice(isOld ? Text(OldVersionText) : Text());
    void SetNotice(const Text& text) noexcept;
    // 지금 알림의 상자다(없으면 null — 시험·진단).
    const ui::Element* NoticeBox() const noexcept;
    // 오른쪽 위에 확대 단계("Zoom 1:1")를 보일지다. 기본은 켬이다. 단계가 바뀌면 또렷해졌다가
    // 바랜다. 미리보기 그림처럼 보기를 옮기지 않는 캔버스는 끈다.
    //
    // 사용 예:
    //   canvas->SetShowsZoomText(false);
    void SetShowsZoomText(bool shows) noexcept;
    // 고칠 수 없는 그래프의 오른쪽 위에 "READ-ONLY"를 크게 쓸지다. 기본은 켬이다. 고칠 수 없는
    // 까닭을 다른 곳에서 알리는 창은 끈다(UE SGraphEditor의 ShowGraphStateOverlay).
    //
    // 사용 예:
    //   canvas->SetShowsReadOnlyText(false);
    void SetShowsReadOnlyText(bool shows) noexcept;
    // 지금 보이는 두 글의 레이블이다(없으면 null — 시험·진단).
    const ui::TextLabel* ZoomLabel() const noexcept;
    const ui::TextLabel* ReadOnlyLabel() const noexcept;
    bool CanCutSelection() const noexcept;
    bool CanPasteClipboard() const noexcept;
    bool CanDuplicateSelection() const noexcept;
    bool CanDeleteSelection() const noexcept;
    bool CanUndoEdit() const noexcept;
    bool CanRedoEdit() const noexcept;

    // 붙이는 자리다(그래프 좌표, GD-V64): 마지막 포인터 이동의 그래프 점, 오른쪽 버튼 pan 중이면
    // 패널 가운데, 아직 움직임이 없으면(SetModel·SetGraph가 지운다) 패널 가운데.
    Vec2 PastePoint() const noexcept;
    // 선택 변경 처리기다(같은 집합이면 부르지 않는다). 처리기는 배치 안(사라진 노드를 뺄 때)·
    // SetModel·SetGraph 안에서도 불린다 — 캔버스를 다시 배치하지 않고 표시만 갱신한다. 처리기에서
    // 몸짓을 취소하거나 그래프를 바꿔도 된다(진행 중인 drag 시작은 멈춘다). 캔버스가 쥔다.
    //
    // 사용 예:
    //   canvas->SetOnSelectionChanged(GraphCanvas::SelectionChangedHandler::CreateLambda(
    //       [this]() noexcept { RefreshDetails(); }));
    void SetOnSelectionChanged(SelectionChangedHandler&& handler) noexcept;
    // 노드 몸통을 왼쪽 버튼으로 두 번 누를 때의 처리기다(UE OnNodeDoubleClicked). 두 번째 누름에서
    // 한 번 부르고, 그 누름은 선택과 끌기를 시작하지 않는다(첫 클릭이 이미 골랐다). 핀, 고급 핀
    // 화살표, 노드 안의 값 편집기가 받은 누름은 세지 않는다. 처리기가 없으면 여느 누름이다. 읽기
    // 전용 그래프에서도 부른다. 캔버스가 쥔다.
    //
    // 사용 예(부르는 에셋 열기):
    //   canvas->SetOnNodeDoubleClicked(GraphCanvas::NodeDoubleClickedHandler::CreateLambda(
    //       [this](Guid node) noexcept { OpenNodeAsset(node); }));
    void SetOnNodeDoubleClicked(NodeDoubleClickedHandler&& handler) noexcept;
    // 연결 drag를 핀 밖에 놓을 때의 처리기다(GD-V30). 처리기가 있으면 내장 노드 생성 메뉴 대신
    // 처리기를 부른다(호스트 대체 — GD-V49). 처리기는 연결 drag 상태를 비운 뒤
    // 불린다 — 캔버스를 바꿔도 된다. 캔버스가 쥔다.
    //
    // 사용 예:
    //   canvas->SetOnConnectionDrop(GraphCanvas::ConnectionDropHandler::CreateLambda(
    //       [this](Vec2 graphPoint, Span<const GraphPinRef> pins) noexcept {
    //           OpenNodeMenu(graphPoint, pins);
    //       }));
    void SetOnConnectionDrop(ConnectionDropHandler&& handler) noexcept;
    // 다른 패널에서 끌어 놓는 것을 받는다(GraphDropHandler). 팔레트(GraphPalette)에서 끈 노드
    // 항목은 캔버스가 스스로 처리하고 처리기에 묻지 않는다. 읽기 전용 그래프와 노드 몸통 위는
    // 처리기에 묻지 않는다. 빈 처리기를 주면 뗀다. 캔버스가 쥔다.
    void SetDropHandler(GraphDropHandler&& handler) noexcept;
    // 에셋 핀 값 칸을 만드는 공장이다. 그 뒤에 만드는 노드부터 쓰므로 SetModel 전에 준다. 없으면
    // 에셋 id를 읽기 전용 글로 보인다. 캔버스가 쥔다.
    //
    // 사용 예:
    //   canvas->SetAssetFieldFactory(GraphAssetFieldFactory::CreateLambda(
    //       [this](GraphAssetFieldArgs&& args) noexcept { return MakeAssetField(Move(args)); }));
    void SetAssetFieldFactory(GraphAssetFieldFactory&& factory) noexcept;
    // 노드 메뉴에서 뺄 종류를 고른다(거짓이면 뺀다). 이 그래프에 두면 반드시 오류인 종류를 숨길 때
    // 쓴다. 도메인 항목(그래프 동작)은 거르지 않는다. 다음에 여는 메뉴부터 쓴다.
    //
    // 사용 예:
    //   canvas->SetMenuTypeFilter(GraphCanvas::MenuTypeFilter::CreateLambda(
    //       [this](Name type) noexcept { return !IsPatchOnly(type); }));
    void SetMenuTypeFilter(MenuTypeFilter&& filter) noexcept;
    // 노드 메뉴에 항목을 더하는 호스트 처리기다(Docs/Design/NodeGraph 11.4.13절 GD-V109a). 노드
    // 종류 하나에 hostItem(예: 함수 에셋 id)을 붙인 항목을 넣는다. 핀에서 연 메뉴면
    // query.fromPins에 맞는 것만 넣는다. 항목의 글은 메뉴가 닫힐 때까지 살아 있어야 한다. 호스트
    // 메뉴(OpenNodeTypeMenu)에는 부르지 않는다. 처리기가 실패하면 메뉴를 열지 않는다. 빈 처리기를
    // 주면 뗀다.
    //
    // 사용 예:
    //   canvas->SetMenuEntrySource(GraphCanvas::MenuEntrySource::CreateLambda(
    //       [this](const nodegraph::GraphMenuQuery& query,
    //              Array<nodegraph::GraphActionEntry>& entries) noexcept {
    //           return library_.AppendEntries(query, entries);
    //       }));
    void SetMenuEntrySource(MenuEntrySource&& source) noexcept;
    // 키로 노드를 만드는 표다(Docs/Design/NodeGraph 11.4.13절 GD-V106 — UE
    // OnSpawnNodeByShortcut). 키 조합에 맞는 항목을 돌려준다(없으면 빈 Optional). 그 키를 누른 채
    // 빈 곳을 왼쪽 클릭하거나, 핀 하나에서 선을 끄는 동안 그 키를 누르면 노드를 만든다. 항목의
    // 글은 만들기가 끝날 때까지 살아 있어야 한다. 처리기 안에서 이 캔버스와 그래프를 바꾸지
    // 않는다. 빈 처리기를 주면 뗀다.
    //
    // 사용 예:
    //   canvas->SetNodeKeySource(GraphCanvas::NodeKeySource::CreateLambda(
    //       [this](const ui::KeyChord& chord) noexcept { return keys_.EntryOf(chord); }));
    void SetNodeKeySource(NodeKeySource&& source) noexcept;

    // 노드 생성 메뉴(Docs/Design/NodeGraph 11.4.7절 GD-V49 — UE SGraphEditorActionMenu)를
    // graphPoint의 패널 자리에 연다. 항목은 지금 그래프·끈 핀(fromPins — 빈 곳이면 빈 목록)으로
    // 모은다 (CollectGraphActions). 고르면 메뉴를 닫고 명령을 Execute 하나(제목 "Add Node" — 도메인
    // 항목은 항목 이름)로 보내 새 노드를 선택한다. 오른쪽 클릭(처리기 없음)·핀 밖 연결 drop(처리기
    // 없음)이 부르고, 호스트가 직접 불러도 된다. 열려 있으면 닫고 다시 연다. 메뉴가 열린 동안 모델
    // 통지(자기 변경 포함)가 오거나 그래프가 바뀌면 닫는다. 오류: 모델·anchor 없음 NotReady, 읽기
    // 전용 Unsupported(Info 로그), 읽기·모으기·열기 오류(Warning 로그).
    //
    // 사용 예(도구 막대 "Add Node" 단추 — 보기 가운데에 연다):
    //   (void)canvas->OpenActionMenu(canvas->View().PanelToGraph(size * 0.5f), {});
    Result<void> OpenActionMenu(Vec2 graphPoint, Span<const GraphPinRef> fromPins,
                                uint32 user = 0) noexcept;
    // 호스트가 거르고 처리하는 노드 메뉴를 같은 자리에 연다(에셋을 끌어 놓았을 때 등). 노드 종류
    // 항목만 보이고 SetMenuTypeFilter와 menu.accepts를 모두 통과한 것만 남는다. 고르면 메뉴를 닫고
    // menu.chosen을 부를 뿐 노드는 만들지 않는다. 그 밖의 규칙과 오류는 OpenActionMenu와 같고,
    // chosen이 비면 InvalidArgument다.
    //
    // 사용 예:
    //   (void)canvas->OpenNodeTypeMenu(
    //       spot.point,
    //       {.accepts = Delegate<bool(Name)>::CreateLambda(
    //            [this](Name type) noexcept { return TakesClip(type); }),
    //        .chosen = Delegate<void(Name, Guid, Vec2)>::CreateLambda(
    //            [this](Name type, Guid graph, Vec2 point) noexcept { Place(type, graph, point);
    //            })},
    //       user);
    Result<void> OpenNodeTypeMenu(Vec2 graphPoint, GraphNodeTypeMenu&& menu,
                                  uint32 user = 0) noexcept;
    // 노드 생성 메뉴를 닫는다(열려 있지 않으면 아무것도 하지 않는다). SetModel·SetGraph·모델 통지·
    // 모델 닫힘도 부른다.
    void CloseActionMenu() noexcept;
    // 노드 생성 메뉴가 열려 있는지다.
    bool ActionMenuOpen() const noexcept;
    // 열린 노드 생성 메뉴다(닫혀 있으면 null — 시험·진단).
    GraphActionMenu* OpenedActionMenu() const noexcept;

    // 연결 drag 중인지다(진단·시험).
    bool ConnectDragOpen() const noexcept {
        return leftGesture_ == LeftGesture::Connect;
    }

    // 연결 옮기기 bracket(Ctrl 핀·연결선 누름 — NG5d2 GD-V41)을 쥔 연결 drag인지다(진단·시험).
    bool ConnectMoveOpen() const noexcept {
        return leftGesture_ == LeftGesture::Connect && connectMove_;
    }

    // 연결 drag의 시작 핀이다(drag 중이 아니면 빈 목록).
    Span<const GraphPinRef> ConnectStartPins() const noexcept {
        return connectPins_.View();
    }

    // 연결 drag의 대상 핀이다(커서 아래 핀 — 시작 핀 자신일 수도 있다).
    const Optional<GraphPinRef>& ConnectTarget() const noexcept {
        return connectTarget_;
    }

    // 피드백 줄 수와 index번째 줄의 문구다(범위 밖이면 빈 Text — 진단·시험).
    usize ConnectFeedbackCount() const noexcept {
        return connectMessages_.Size();
    }

    Text ConnectFeedbackText(usize index) const noexcept;
    // 핀이 연결 drag 흐림으로 그려지는지다(GD-V29).
    bool IsPinDimmed(const GraphPinRef& pin) const noexcept;
    // 미리보기 선 수와 index번째 선이다(GD-V27 — 패널 좌표, 범위 밖이면 비었다).
    usize PreviewWireCount() const noexcept;
    Optional<GraphPreviewWire> PreviewWireAt(usize index) const noexcept;

    // 화살표의 끝을 끌어 다시 잇는 중인가다(11.4.23절 GD-V173).
    bool IsRelinking() const noexcept {
        return leftGesture_ == LeftGesture::Relink;
    }

    // 그리는 marquee 사각형이다(그래프 좌표 — 움직임 문턱을 넘은 뒤만, 진단·시험).
    Optional<Box2<float>> MarqueeBox() const noexcept;
    // 노드 drag bracket이 열려 있는지다(진단·시험).
    bool NodeDragOpen() const noexcept {
        return leftGesture_ == LeftGesture::NodeDrag;
    }

    // 주석 크기 조절 bracket이 열려 있는지다(진단·시험).
    bool CommentResizeOpen() const noexcept {
        return leftGesture_ == LeftGesture::CommentResize;
    }

    // 그리기 순서 index번째 노드 Element다(선택되지 않은 노드 다음 선택 노드 — 적중은 역순, 범위
    // 밖이면 null).
    const GraphNodeElement* PaintedNodeAt(usize index) const noexcept;
    // 마지막 배치에서 화면에 걸친 노드의 수와 그 index번째다(그리는 순서, 범위 밖이면 null —
    // 시험·진단).
    usize VisibleNodeCount() const noexcept;
    const GraphNodeElement* VisibleNodeAt(usize index) const noexcept;

    // 연결선 표 줄 수다(진단 — 지금 그래프 간선 수).
    usize WireCount() const noexcept;
    // edge 연결선의 마지막 그리기 모양(강조 적용 뒤)이다. 표에 없으면 비었다(화면 밖이면 마지막으로
    // 그린 모양).
    Optional<GraphWireLook> PaintedWireLook(const nodegraph::GraphEdge& edge) const noexcept;
    // edge 연결선의 마지막 그리기에서 띠의 가장 센 크기다(띠가 없으면 0 — 시험·진단).
    float PaintedWireSignal(const nodegraph::GraphEdge& edge) const noexcept;
    // 연결선 선분을 다시 나눈 횟수다(진단 — pan은 늘리지 않고 끝 노드 이동은 닿은 선만큼 늘린다).
    uint64 WireSegmentBuildCount() const noexcept;
    // 끝점, 색과 두께를 다시 정한 연결선 수의 누계다(증분 갱신 시험·진단 — 11.4.16절 GD-V137).
    uint64 WirePlaceCount() const noexcept;
    uint64 WireLookCount() const noexcept;

    // 노드 Element 수와 찾기다(시험·진단).
    usize NodeElementCount() const noexcept;
    const GraphNodeElement* FindNodeElement(Guid node) const noexcept;
    // node가 두 노드 사이의 화살표 위에 놓이는 연결 노드인가다(11.4.23절 GD-V169). 자리를 캔버스가
    // 정하므로 옮길 수 없고, 문서에 적힌 자리는 뜻이 없다. 보이는 그래프에 없으면 거짓이다.
    //
    // 사용 예(노드의 자리로 판정하기 앞):
    //   if (canvas.IsLinkNode(node)) {
    //       continue;
    //   }
    bool IsLinkNode(Guid node) const noexcept;
    // 화살표의 층이다(시험·진단).
    const GraphArrowLayer* ArrowLayer() const noexcept;
    // 마지막 배치에서 node가 화면에 걸쳤는지다. 보이지 않는 노드의 일을 미룰 때 쓴다.
    bool IsNodeInView(Guid node) const noexcept;
    // 그리기 순서 index번째 노드 Element다(그래프 노드 순서 — 범위 밖이면 null).
    const GraphNodeElement* NodeElementAt(usize index) const noexcept;

    // 노드를 전부 다시 만든 횟수다(증분 갱신 시험·진단).
    uint64 NodeRebuildCount() const noexcept {
        return nodeRebuildCount_;
    }

    Vec2 ComputeDesiredSize(float) const noexcept override;
    Result<void> Arrange(const ui::Geometry& geometry) noexcept override;
    Result<void> OnPaint(ui::PaintList& list, int32 layer) const noexcept override;
    ui::PointerReply OnPointerEvent(const ui::PointerEvent& event) noexcept override;
    void OnPointerCaptureLost(ui::PointerSource source, uint32 user,
                              uint32 pointer) noexcept override;
    void OnMouseLeave(uint32 user) noexcept override;
    ui::DragOverReply OnDragOver(const ui::DragEvent& event) noexcept override;
    void OnDragLeave(const ui::DragEvent& event) noexcept override;
    bool OnDrop(const ui::DragEvent& event) noexcept override;
    // 누르면 초점을 받는다(캔버스 키와 편집 명령 목록 — NG5f1).
    bool SupportsKeyboardFocus() const noexcept override {
        return true;
    }

    ui::KeyReply OnKeyEvent(const ui::KeyEvent& key) noexcept override;
    void OnKeyCancelled(uint32 userId, input::Key key) noexcept override;
    void OnFocusLost(uint32 userId) noexcept override;
    void OnFocusHolderEnabledChanged(uint32 user, bool enabled) noexcept override;
    void OnFocusWithinChanged(uint32 user, bool within) noexcept override;
    // 주석 제목은 이동, 가장자리는 크기 조절 커서다(고칠 수 있을 때만).
    input::MouseCursor QueryMouseCursor(Vec2 position) const noexcept override;

private:
    // 왼쪽 버튼 몸짓이다.
    enum class LeftGesture : uint8 {
        None,
        // 노드나 주석 제목(pressIsComment_)을 눌렀다(문턱 안 — 떼면 클릭, 넘으면 drag).
        NodePress,
        // 노드·주석 drag bracket이 열렸다.
        NodeDrag,
        // 테두리 노드의 테두리를 눌렀다(문턱 안 — 떼면 클릭, 넘으면 연결 drag — 11.4.23절).
        BorderPress,
        // 주석 가장자리를 눌렀다(문턱 안 — 떼면 클릭, 넘으면 크기 조절).
        CommentEdgePress,
        // 주석 크기 조절 bracket이 열렸다.
        CommentResize,
        // 빈 곳·연결선을 눌렀다(문턱 안 — 떼면 선택 비움, 넘으면 marquee).
        Marquee,
        // 핀에서 연결 drag 중이다(NG5d — 문턱 없이 누를 때부터).
        Connect,
        // 화살표의 끝을 끄는 중이다(11.4.23절 GD-V173 — 문턱 없이 누를 때부터).
        Relink,
        // 자르기 선을 긋는 중이다(11.4.15절 GD-V128 — 문턱 안에서 떼면 누른 연결선 하나).
        Slice,
        // 핀을 Shift로 눌렀다(문턱 안에서 떼면 표시, 넘으면 연결 복사 — 11.4.15절 GD-V129).
        PinMark,
        // 노드의 단추를 눌렀다(11.4.11절 ME0c·11.4.17절 — 놓을 때 위에 있으면 그 일을 한다, drag
        // 없음).
        ButtonPress,
        // 노드의 표시를 눌렀다(11.4.25절 GD-V184 — 놓을 때 정한다, drag 없음).
        NodeMarkPress,
        // 취소·실패한 몸짓이다(버튼을 뗄 때 capture만 놓는다).
        Ended
    };

    // drag하는 노드(또는 주석)와 시작 자리(그래프 좌표)다.
    struct DragNode {
        Guid node;
        Vec2 start;
    };

    // 화살표의 끝을 끄는 동안의 상태다(11.4.23절 GD-V173).
    struct RelinkDrag {
        explicit RelinkDrag(Allocator& allocator) noexcept : links(allocator) {
        }

        GraphArrowEnd end;
        // 옮길 연결 노드다. 비었으면 edge를 옮긴다.
        Array<Guid> links;
        nodegraph::GraphEdge edge;
        // 포인터 아래의 새 끝과, 그리로 옮길 수 있는가다.
        Optional<GraphPinRef> target;
        bool allowed = false;
    };

    // 노드 하나의 화면 상태다(인접 간선 — GD15, 다시 채움 판단용 배치 값).
    struct NodeEntry {
        explicit NodeEntry(Allocator& allocator) noexcept
            : edgesIn(allocator), edgesOut(allocator), bubble(allocator) {
        }

        SharedPtr<GraphNodeElement> element;
        Array<nodegraph::GraphEdge> edgesIn;
        Array<nodegraph::GraphEdge> edgesOut;
        bool showAdvanced = false;
        bool collapsed = true;
        bool bubbleVisible = false;
        // 제목이 접은 그래프의 이름이다(이름이 바뀌면 다시 채운다).
        bool hasGraphTitle = false;
        String bubble;
        // 거꾸로 흐르는 재경유다(11.4.15절 GD-V123 — 자기나 이웃 노드가 바뀔 때 PlaceReroute가
        // 정한다).
        bool rerouteReversed = false;
        // staleWireNodes_·staleLookNodes_에 담겨 있다.
        bool wiresStale = false;
        bool looksStale = false;
        // 핀 흐림을 정한 연결 drag 판정의 번호다(connectDimEpoch_와 다르면 다시 정한다).
        uint32 dimEpoch = 0;
        // 처리기가 마지막으로 답한 상태다(범위 안으로 자른 값). 노드를 다시 채워도 남는다.
        GraphNodeActivity activity;
        // 처리기가 답한 표시와 그때의 nodeMarkRevision_이다. 다르면 보일 때 다시 묻는다.
        GraphNodeMark mark;
        uint64 markRevision = 0;
    };

    // 노드 하나의 진단 표지다(가장 높은 심각도와 줄로 나눈 글 전부).
    struct DiagnosticMark {
        explicit DiagnosticMark(Allocator& allocator) noexcept : message(allocator) {
        }

        nodegraph::GraphDiagnosticSeverity severity = nodegraph::GraphDiagnosticSeverity::Info;
        String message;
        uint32 count = 0;
    };

    // 노드가 가진 하위 그래프들(더 안쪽까지) 안에 있는 진단의 수와 가장 높은 심각도다.
    struct NestedIssues {
        nodegraph::GraphDiagnosticSeverity severity = nodegraph::GraphDiagnosticSeverity::Info;
        uint32 count = 0;
    };

    // 통지에서 모은 간선 더하기·빼기다(다음 배치에서 인접 표에 차례로 반영 — order는 쓰지 않는다).
    struct PendingEdge {
        bool added = false;
        nodegraph::GraphEdge edge;
    };

    // 하위 그래프 안의 진단 수를 다음 배치에서 다시 세게 한다.
    void RequestNestedIssueSync() noexcept;
    void SyncNestedIssues() noexcept;
    Result<void> CollectNestedIssues(const nodegraph::GraphDocument& document,
                                     HashMap<Guid, NestedIssues>& out) const noexcept;
    // 누른 노드 하나를 지운다(재경유의 Alt 누름 — GD-V125). 읽기 전용이면 아무것도 하지 않는다.
    void DeletePressedNode(Guid node) noexcept;
    // 사용자가 지우는 길이다(물은 뒤 같은 길을 다시 간다).
    enum class DeleteKind : uint8 {
        Selection,
        Cut,
        Reconnect,
        Pressed
    };
    // 처리기에 물었으면 참이다(그러면 지우지 않는다). pressed는 DeleteKind::Pressed의 노드다.
    bool AsksBeforeDelete(DeleteKind kind, Span<const Guid> doomed, Guid pressed = {}) noexcept;
    // 지우라는 답을 받은 뒤다. 다시 묻지 않고 지운다.
    void RunConfirmedDelete(DeleteKind kind, Guid pressed) noexcept;

    // 핀 하나의 노드 Element와 그 방향 핀 줄 번호다(node가 nullptr이면 없음).
    struct PinSlot {
        const GraphNodeElement* node = nullptr;
        usize index = 0;
    };

    // 왼쪽 버튼 사건이다(GraphCanvasGestures.cpp). 처리하지 않으면 비었다.
    Optional<ui::PointerReply> HandleLeftPointer(const ui::PointerEvent& event,
                                                 Vec2 local) noexcept;
    // 누름 대상으로 몸짓을 시작한다.
    ui::PointerReply BeginLeftGesture(const ui::PointerEvent& event, Vec2 local) noexcept;
    ui::PointerReply MoveLeftGesture(const ui::PointerEvent& event, Vec2 local) noexcept;
    ui::PointerReply EndLeftGesture(const ui::PointerEvent& event) noexcept;
    // 누른 노드나 주석으로 선택을 바꾼다(drag면 끌기 시작 규칙, 아니면 클릭 규칙). 노드와 주석은
    // 한 선택처럼 군다: 하나만 고르면 다른 쪽 선택도 비운다. 오류: 할당 실패(선택은 그대로).
    Result<void> SelectPressed(bool drag, const GraphPointerModifiers& modifiers) noexcept;
    // 문턱을 넘은 첫 이동에서 선택을 정하고 노드 drag bracket을 연다(실패면 Ended).
    void StartNodeDrag(const GraphPointerModifiers& modifiers) noexcept;
    // 노드 drag나 주석 크기 조절의 bracket을 닫는다(commit 실패면 되돌린다 — 열린 채 두지 않는다).
    void FinishNodeDrag(bool commit) noexcept;
    // 그 bracket이 열려 있는지다.
    bool DragBracketOpen() const noexcept {
        return leftGesture_ == LeftGesture::NodeDrag || leftGesture_ == LeftGesture::CommentResize;
    }

    // drag bracket을 갱신한다(거부는 거짓 — 몸짓마다 Warning 한 번).
    bool SendDragUpdate(const nodegraph::GraphCommandList& list) noexcept;
    // 누른 포인터(source·user·pointer)의 사건인지다.
    bool IsPressPointer(const ui::PointerEvent& event) const noexcept;
    // 기준 노드 격자 맞춤으로 선택 노드를 옮긴다(bracket 갱신).
    void UpdateNodeDrag(Vec2 graphCursor) noexcept;
    void UpdateMarquee(Vec2 graphCursor) noexcept;
    // 몸짓 상태를 비운다(노드 drag bracket은 부른 쪽이 닫고, 아직 열린 옮기기 bracket은 되돌린다).
    void ResetLeftGesture() noexcept;
    // 핀 누름이다(수식키로 연결 drag·끊기·옮기기·복사 — NG5d2 GD-V38).
    ui::PointerReply PressPin(const ui::PointerEvent& event, const GraphPinRef& pin,
                              Vec2 local) noexcept;
    // 연결선 누름이다(Alt 자르기·Ctrl 옮기기 — GD-V39·GD-V128). marquee로 넘기면 비었다.
    Optional<ui::PointerReply> PressWire(const ui::PointerEvent& event, const GraphHit& hit,
                                         Vec2 local) noexcept;
    // 왼쪽 몸짓이 하던 일을 지금까지의 결과로 끝낸다(오른쪽 버튼이 확대로 넘겨받을 때 — GD-V130).
    // 끝낼 수 없는 몸짓(연결·자르기·핀 표시·화살표 줄)이면 그대로 두고 거짓이다.
    bool YieldLeftGesture() noexcept;
    // marquee 미리보기를 선택으로 정한다.
    void CommitMarquee() noexcept;

    // 연결선 편집이다(GraphCanvasWireEdit.cpp — 11.4.15절 NG6c2).
    // 지금 그래프를 고칠 수 있는지다(열린 쓰기 모델).
    bool WiresEditable() const noexcept;
    // edge 위 graphPoint에 재경유를 넣고 그것만 고른다(GD-V127).
    void InsertRerouteOn(const nodegraph::GraphEdge& edge, Vec2 graphPoint) noexcept;
    // 자르기를 시작한다. wire는 누른 자리의 연결선이다(없으면 비었다).
    ui::PointerReply BeginSlice(const ui::PointerEvent& event, const Optional<GraphHit>& wire,
                                Vec2 local) noexcept;
    // 걸린 연결선을 표시하고 점선을 놓는다(배치에서 — 연결선을 놓은 뒤).
    void PlaceSlice() noexcept;
    // 놓는다: Alt를 누르고 있으면 걸린 연결을 끊는다.
    void EndSlice(const ui::PointerEvent& event) noexcept;
    // line에 걸린 보이는 연결선이다. 오류: 할당 실패.
    Result<void> CollectSlicedWires(const GraphSliceLine& line,
                                    Array<nodegraph::GraphEdge>& out) const noexcept;

    // 핀 표시다(GraphCanvasPinMark.cpp — 11.4.15절 GD-V129).
    // 문턱을 넘은 Shift 끌기다. 연결이 있으면 건너편 핀들에서 끌고(복사), 없으면 끝난다.
    void StartPinCopy(Vec2 local) noexcept;
    // Shift+클릭이다: 표시하거나, 표시한 핀과 잇거나, 같은 핀이면 지운다. local은 클릭한 자리다.
    void ClickMarkPin(const GraphPinRef& pin, Vec2 local) noexcept;
    void SetMarkedPin(const Optional<GraphPinRef>& pin) noexcept;
    // 표시한 핀에서 over까지 이을 때의 두 핀이다(재경유 점은 상대와 반대 방향의 핀을 고른다).
    // 표시한 핀이 없거나 같은 핀이면 거짓이다.
    bool ResolveMarkPins(const GraphPinRef& over, GraphPinRef& start,
                         GraphPinRef& target) const noexcept;
    // 표시한 동안 over에 이을 수 있는지를 상자로 보인다(비었거나 같은 핀이면 지운다). force면 같은
    // 핀이어도 다시 판정한다.
    void ShowMarkFeedback(const Optional<GraphPinRef>& over, bool force) noexcept;
    // 피드백 상자를 커서(패널) 옆에 둔다.
    void AnchorMarkFeedback(Vec2 local) noexcept;
    // 배치가 노드를 맞춘 뒤 표시한 핀이 아직 있는지 본다(없거나 읽기 전용이면 지운다).
    void ValidateMark() noexcept;
    // 올라간 핀과 표시한 핀의 바탕을 노드 Element에 맞춘다. force면 같아도 다시 건다(Element를 새로
    // 만든 뒤).
    void UpdatePinCues(bool force) noexcept;
    // hover·표시한 핀으로 연결선 강조 대상을 정한다.
    void UpdateEmphasis() noexcept;

    // 오른쪽 버튼 pan·확대다(GraphCanvasPan.cpp — 11.4.15절 GD-V130).
    ui::PointerReply BeginPan(const ui::PointerEvent& event, Vec2 local) noexcept;
    ui::PointerReply MovePan(const ui::PointerEvent& event) noexcept;
    ui::PointerReply EndPan(const ui::PointerEvent& event) noexcept;
    // pan 대신 확대할지다(왼쪽·가운데 버튼이나 Alt를 함께 누름).
    bool PanZooms(const ui::PointerEvent& event) const noexcept;
    // 움직이지 않은 오른쪽 클릭의 문맥 메뉴다.
    void OpenMenuUnderPress(uint32 user) noexcept;

    // 누른 포인터를 기록한다(몸짓 시작).
    void RecordPress(const ui::PointerEvent& event) noexcept;
    // edges의 건너편 핀(중복 없이 간선 순서)을 out에 모은다. direction은 이쪽 핀의 방향이다.
    Result<void> CollectOppositePins(Span<const nodegraph::GraphEdge> edges,
                                     nodegraph::PinDirection direction,
                                     Array<GraphPinRef>& out) noexcept;
    // 지금 그래프에서 pin에 닿은 간선을 out에 모은다(그래프 간선 순서).
    Result<void> CollectPinEdges(const GraphPinRef& pin, Array<nodegraph::GraphEdge>& out) noexcept;
    // edges를 끊고 그래서 한쪽 끝을 잃는 노드를 지우는 명령을 list에 더한다(NodeGraph 10.2절).
    // 실패하면 Warning을 남기고 거짓이다.
    bool BuildLinkBreaks(Span<const nodegraph::GraphEdge> edges,
                         nodegraph::GraphCommandList& list) noexcept;
    // 옮기기가 끊은 nodes가 다시 양 끝의 간선을 가졌는지다.
    bool MoveKeepsLinkEnds(const SharedPtr<GraphViewModel>& model, Span<const Guid> nodes) noexcept;
    // edges를 Execute 하나로 끊는다(실패는 Warning).
    void BreakEdges(Span<const nodegraph::GraphEdge> edges, const Text& title) noexcept;
    // bracket을 열어 edges를 끊고 pins에서 연결 drag를 시작한다(실패면 bracket을 되돌린다).
    ui::PointerReply StartConnectMove(Span<const nodegraph::GraphEdge> edges,
                                      Span<const GraphPinRef> pins,
                                      const Optional<GraphPinRef>& target, const Text& title,
                                      Vec2 local) noexcept;
    // 옮기기 bracket을 닫는다(commit 실패면 되돌린다 — 열린 채 두지 않는다). commit에 성공했을
    // 때만 true다(되돌림·이미 닫힘은 false).
    bool CloseConnectMove(const SharedPtr<GraphViewModel>& model, bool commit) noexcept;
    // 연결 drag다(GraphCanvasConnect.cpp — NG5d1). pins에서 끌고 처음 대상은 target이다.
    ui::PointerReply BeginConnect(Span<const GraphPinRef> pins, const Optional<GraphPinRef>& target,
                                  Vec2 local) noexcept;
    void MoveConnect(Vec2 local) noexcept;
    // 놓는다: 대상 핀이면 허용된 연결을 Execute 하나로(옮기기는 bracket commit), 핀 밖이면 drop
    // 처리기다.
    void EndConnect(Vec2 local) noexcept;
    // 연결 drag 상태(시작 핀·대상·판정·피드백·흐림·미리보기)를 비운다.
    void DiscardConnect() noexcept;
    // 대상을 바꾸고(force면 같아도) 시작 핀마다 다시 판정해 피드백을 만든다.
    void UpdateConnectTarget(const Optional<GraphPinRef>& target, bool force) noexcept;
    // starts와 target을 판정해 피드백 문구와 상자를 만든다(target이 비면 "새 노드" 줄이다).
    void BuildFeedback(Span<const GraphPinRef> starts,
                       const Optional<GraphPinRef>& target) noexcept;
    // 시작 핀 start와 other를 판정한다.
    Result<nodegraph::ConnectCheck> CheckConnectPins(const nodegraph::GraphReadView& view,
                                                     const GraphPinRef& start,
                                                     const GraphPinRef& other) noexcept;
    // lines를 피드백 상자로 보인다(비면 지운다). 줄의 글을 가져간다.
    void ShowConnectLines(Array<GraphConnectLine>& lines) noexcept;
    // 피드백 상자(ui::ToolTip)를 지금 문구로 다시 만들어 덧층에 둔다(문구가 없으면 지운다).
    void RebuildConnectFeedback() noexcept;
    // 노드 하나의 핀 흐림을 시작 핀 판정으로 다시 정한다.
    void ApplyConnectDims(const nodegraph::GraphReadView& view, GraphNodeElement& element) noexcept;
    // 모든 노드의 핀 흐림을 다시 정한다(읽기 한 번).
    void ApplyAllConnectDims() noexcept;
    // 바깥 변경 뒤 시작 핀·대상을 다시 확인한다(배치에서 — 없는 핀은 빼고, 남은 것이 없으면 끝).
    void RevalidateConnect() noexcept;
    // 배치 전 drop에서 pins를 모델에 있는 것(노드·같은 방향 핀)만 남긴다. 남은 것이 없거나 읽지
    // 못하면 false다(원인 로그).
    bool KeepLiveConnectPins(const SharedPtr<GraphViewModel>& model,
                             Array<GraphPinRef>& pins) noexcept;
    // 미리보기 선과 피드백 자리를 정한다(배치에서 — 노드를 놓은 뒤).
    void PlaceConnectPreview() noexcept;
    void PlaceWirePreview() noexcept;
    bool IsConnectStart(const GraphPinRef& pin) const noexcept;
    // 시작 핀의 연결선 모양이다(미리보기 선).
    GraphWireLook ConnectStartLook(const GraphPinRef& pin) const noexcept;

    // 선택 노드 이동 명령(배치 복사 + 위치)을 list에 더한다.
    Result<void> AppendMoves(const GraphViewRead& read, Span<const DragNode> nodes, Vec2 delta,
                             nodegraph::GraphCommandList& list) noexcept;
    // 선택을 바꾸고(같으면 그대로) 노드 선택 그림을 맞추고 알린다.
    void CommitSelection(OrderedSet<Guid>&& next, OrderedSet<Guid>&& nextComments) noexcept;
    // 화면에 없는 노드를 선택에서 뺀다(배치에서).
    void PruneSelection() noexcept;
    // 노드 선택 그림을 선택(marquee 중이면 미리보기)으로 맞춘다.
    void ApplySelectionLook() noexcept;
    bool ShownSelected(Guid node) const noexcept;
    // nodes의 시작 자리를 모은다(시작 자리는 문서 배치 — 없으면 노드 Element 자리).
    Result<void> CollectNodePlaces(const GraphViewRead& read, const OrderedSet<Guid>& nodes,
                                   Array<DragNode>& out) noexcept;

    // 주석 상자다(GraphCanvasComments.cpp — 11.4.12절 NG6b1).
    //
    // 주석을 다음 배치에서 문서에 맞춘다.
    void RequestCommentSync() noexcept;
    // 모은 주석 변경을 주석 층에 반영한다(배치에서 — 읽기 한 번).
    void SyncComments() noexcept;
    // 주석 테두리를 선택(marquee 중에는 미리보기)에 맞춘다.
    void ApplyCommentSelectionLook() noexcept;
    // 점 아래 주석의 제목이나 가장자리를 hit에 채운다(없으면 거짓이고 hit은 그대로다).
    bool HitTestComments(Vec2 graphPoint, GraphHit& hit) const noexcept;
    // 점 아래 노드나 그 핀·화살표 줄을 hit에 채운다(없으면 거짓이고 hit은 그대로다).
    bool HitTestNodes(Vec2 panelPoint, GraphHit& hit) const noexcept;
    // 점 아래 가장 가까운 연결선을 hit에 채운다(없으면 거짓이고 hit은 그대로다).
    bool HitTestWires(Vec2 panelPoint, GraphHit& hit) const noexcept;
    // 고른 주석을 문서 순서로 out에 더한다(모델이 있어야 한다).
    Result<void> CollectSelectedComments(Array<Guid>& out) const noexcept;
    // 고른 노드·주석의 화면 상자를 out에 더한다(재지 않은 노드는 뺀다).
    Result<void> CollectSelectionBoxes(Array<Box2<float>>& out) const noexcept;
    // 그래프의 모든 노드와 주석 상자다. 자리는 문서 배치, 노드 크기는 측정이다(재지 않은 노드는
    // 담지 않는다 — 크기를 몰라 안에 들었는지 정할 수 없다).
    Result<void> CollectGraphBoxes(const GraphViewRead& read, Array<GraphBoxItem>& outNodes,
                                   Array<GraphBoxItem>& outComments) const noexcept;
    // comments 안에 완전히 든 노드와 주석을 두 집합에 더한다(GD-V93).
    Result<void> AppendCommentContents(const GraphViewRead& read, OrderedSet<Guid>& nodes,
                                       OrderedSet<Guid>& comments) noexcept;
    // 옮길 노드와 주석의 시작 자리를 모은다. withContents면 고른 주석 안에 든 것도 담는다.
    Result<void> CollectMovedPlaces(bool withContents, Array<DragNode>& outNodes,
                                    Array<DragNode>& outComments) noexcept;
    // 주석 이동·지우기 명령을 list에 더한다.
    Result<void> AppendCommentMoves(const GraphViewRead& read, Span<const DragNode> comments,
                                    Vec2 delta, nodegraph::GraphCommandList& list) noexcept;
    Result<void> AppendCommentRemovals(Span<const Guid> comments,
                                       nodegraph::GraphCommandList& list) noexcept;

    // 문턱을 넘은 첫 이동에서 주석 크기 조절 bracket을 연다(실패면 Ended — GD-V94).
    void StartCommentResize() noexcept;
    void UpdateCommentResize(Vec2 graphCursor) noexcept;
    // 지금 문서의 주석을 out에 복제한다. 오류: NotFound, 읽기·할당 실패.
    Result<void> CopyComment(Guid comment, nodegraph::CommentBox& out) const noexcept;
    // 이름 칸을 처음 쓸 때 만든다(GraphCanvasCommentEdit.cpp — GD-V95).
    Result<void> MakeCommentRenameBox() noexcept;
    // 단축키로 만들기다. 만들고 연 이름 칸이 그 키의 글자를 받지 않게 한다.
    void CreateCommentFromKey() noexcept;
    // 이름 칸을 닫는다. commit이면 바뀐 글을 명령 하나로 넣고, returnFocus면 초점을 캔버스로
    // 돌린다. 열려 있지 않으면 아무것도 하지 않는다.
    void CloseCommentRename(bool commit, bool returnFocus) noexcept;
    ui::KeyReply OnCommentRenameKey(const ui::KeyEvent& key) noexcept;
    // 칸을 연 키를 아직 누르고 있는지를 적는다. 그동안 그 키의 글자를 버리고 칸의 IME를 끈다.
    void SetRenameSwallowText(bool swallow) noexcept;
    // 열린 칸의 글을 out에 담는다. 조합하던 글자를 먼저 확정한다. 연 뒤에 바뀌지 않았으면
    // 거짓이다. 오류: 할당 실패.
    Result<bool> TakeRenameText(ui::EditableTextBox& box, String& out) noexcept;
    // 이름 칸을 주석 제목 자리에 놓는다(주석이 사라졌으면 닫는다).
    Result<void> PlaceCommentRename(const ui::Geometry& geometry) noexcept;

    // 노드 이름 고치기다(GraphCanvasNodeRename.cpp — 11.4.21절). ReadNodeName은 고칠 이름이 없으면
    // 거짓이다. 오류: NotFound, 읽기·할당 실패.
    Result<bool> ReadNodeName(Guid node, String& out) const noexcept;
    bool HasNodeName(Guid node) const noexcept;
    // 고른 것이 그 노드 하나뿐인지다.
    bool IsOnlySelected(Guid node) const noexcept;
    Result<void> MakeNodeRenameBox() noexcept;
    Result<nodegraph::NodeNameCheck> BuildNodeRename(Guid node, StringView name,
                                                     nodegraph::GraphCommandList& out) noexcept;
    // 칸의 글을 검사해 까닭을 보이거나 지운다. 문제가 있으면 거짓이다.
    bool CheckNodeRename() noexcept;
    void CloseNodeRename(bool commit, bool returnFocus) noexcept;
    ui::KeyReply OnNodeRenameKey(const ui::KeyEvent& key) noexcept;
    // 고치던 노드가 사라졌으면 칸을 닫고 글을 버린다.
    void DropLostNodeRename(const nodegraph::GraphChange& change) noexcept;
    // 칸을 노드 제목 자리에 놓는다.
    Result<void> PlaceNodeRename(const ui::Geometry& geometry) noexcept;
    // 만든 노드 가운데 고칠 이름이 있는 첫 노드의 칸을 연다.
    void RenameNewNode(Span<const Guid> added, uint32 user) noexcept;
    // 이 누름 뒤에 이름을 고쳐야 하는지다(혼자 고른 노드의 제목 글자를 수식키 없이 다시 누름).
    bool PressesNodeName(const ui::PointerEvent& event, Guid node, Vec2 graphPoint) const noexcept;
    void StartNodeRenameTimer(Guid node, uint32 user) noexcept;
    void CancelNodeRenameTimer() noexcept;
    void OnNodeRenameTimer() noexcept;
    // 열린 이름 칸(주석이나 노드)을 닫고 예약을 거둔다. 인자는 CloseCommentRename과 같다.
    void CloseRename(bool commit, bool returnFocus) noexcept;
    // 이름 칸이 열려 있고 초점을 쥐었는지다.
    bool RenameFocused() const noexcept;
    // 이름 칸과 예약의 콜백을 끊는다(캔버스가 사라지기 전).
    void DetachRename() noexcept;

    void OnModelChanged(const nodegraph::GraphChangeBatch& batch, bool own) noexcept override;
    void OnModelClosed() noexcept override;

    // 핀 값 반영이다(GraphCanvasPinValues.cpp — GraphPinValueSink).
    GraphPinValueCommit CommitPinValue(Guid node, Name pin,
                                       const nodegraph::GraphPinValue& value) noexcept override;
    bool BeginPinValueInteraction(Guid node, Name pin,
                                  nodegraph::GraphPinValueKind kind) noexcept override;
    GraphPinValueCommit
    UpdatePinValueInteraction(Guid node, Name pin,
                              const nodegraph::GraphPinValue& value) noexcept override;
    void EndPinValueInteraction(bool commit) noexcept override;
    bool ReturnPinValueFocus(uint32 user) noexcept override;
    Result<GraphAssetField> MakeAssetField(GraphAssetFieldArgs&& args) noexcept override;
    // 안쪽 핀 편집이다(GraphCanvasInnerPins.cpp — GraphInnerPinHost).
    void ConnectInnerPins(Guid node, const GraphInnerLink& link) noexcept override;
    void BreakInnerPin(Guid node, const GraphInnerPinRef& pin) noexcept override;
    bool SetInnerPinValue(Guid node, const GraphInnerPinRef& pin, float value) noexcept override;
    void OpenInnerPinMenu(Guid node, const GraphInnerPinRef& pin, Vec2 windowPoint,
                          uint32 user) noexcept override;
    // contextInnerPin_의 메뉴다.
    Result<SharedPtr<ui::Element>> MakeInnerPinMenu(ui::MenuBuilder& menu) noexcept;
    // 읽지 못한 핀 값을 (노드, 핀)마다 Warning 한 번 남긴다.
    void LogPinValueIssues(const GraphNodeContent& content) noexcept;

    // 내장 노드 생성 메뉴를 열 수 있는지다(anchor·편집 가능한 모델).
    bool ActionMenuAvailable() const noexcept;
    // 핀 밖 drop이 새 노드를 놓을 수 있는지다(drop 처리기 또는 내장 메뉴 — "Place a new node."
    // 피드백).
    bool CanPlaceNode() const noexcept;
    // 메뉴 anchor factory다(menuEntries_를 복사한 GraphActionMenu).
    Result<SharedPtr<ui::Element>> MakeActionMenu() noexcept;
    // 두 노드 메뉴를 여는 공통 길이다. host.chosen이 있으면 호스트 메뉴다.
    Result<void> OpenMenu(Vec2 graphPoint, Span<const GraphPinRef> fromPins,
                          GraphNodeTypeMenu&& host, uint32 user) noexcept;
    // 모은 항목에서 보이지 않을 것을 뺀다.
    void FilterMenuEntries() noexcept;
    // 호스트 처리기(SetMenuEntrySource)의 항목을 더한다.
    Result<void> AppendSourceEntries(const nodegraph::GraphMenuQuery& query) noexcept;
    // 주석 만들기와 여기에 붙이기 항목을 더한다(핀에서 연 메뉴와 호스트 메뉴는 빼고 — GD-V92·
    // GD-V111). 붙이기는 클립보드에 그래프 조각이 있을 때만이다.
    Result<void> AppendCanvasActions() noexcept;
    // 노드의 메뉴 대신 그 부품의 메뉴를 열 때 그 부품이다. 둘 다 비었으면 노드의 메뉴다.
    struct ContextMenuPart {
        Optional<GraphNodeButton> button{};
        Optional<GraphInnerPinRef> innerPin{};
    };

    // 문맥 메뉴를 연다(상태를 두고 anchor를 연다 — 선택 규칙은 부른 쪽).
    Result<void> OpenContextMenuAt(GraphContextMenuKind kind, Guid node, const GraphPinRef& pin,
                                   Vec2 graphPoint, uint32 user,
                                   const ContextMenuPart& part) noexcept;
    // 보이지 않는 메뉴 자리 anchor를 자식으로 만든다(실패는 Error 로그와 null — what은 그 이름).
    SharedPtr<ui::MenuAnchor> AddMenuAnchor(ui::MenuAnchor::MenuFactory&& factory,
                                            StringView what) noexcept;
    // 팝업 anchor factory다(OpenPopup이 둔 내용을 넘긴다).
    Result<SharedPtr<ui::Element>> TakePopup() noexcept;
    void OnPopupOpenChanged(bool open) noexcept;
    // 문맥 메뉴 anchor factory다(열 때 모델을 한 번 읽어 항목을 짓는다 — 항목이 없으면 NotFound).
    Result<SharedPtr<ui::Element>> MakeContextMenu() noexcept;
    Result<void> BuildNodeContextMenu(ui::MenuBuilder& menu) noexcept;
    Result<void> BuildPinContextMenu(ui::MenuBuilder& menu) noexcept;
    Result<void> BuildCommentContextMenu(ui::MenuBuilder& menu) noexcept;
    // Delete·Cut·Copy·Duplicate 항목이다(노드 메뉴와 주석 메뉴가 함께 쓴다). 읽기 전용이면 Copy만
    // 남는다.
    void AddSelectionEntries(ui::MenuBuilder& menu, bool deletable) noexcept;
    // Rename 항목이다(F2를 함께 보인다).
    void AddRenameEntry(ui::MenuBuilder& menu, Delegate<void()>&& rename) noexcept;
    // 확장 처리기를 section으로 부른다.
    void ExtendContextMenu(ui::MenuBuilder& menu, StringView section) noexcept;
    // 문맥 메뉴의 문맥이다(selection은 selectionScratch_를 빌린다).
    GraphContextMenuContext MakeContextMenuContext(GraphContextMenuKind kind, Guid node,
                                                   const GraphPinRef& pin,
                                                   const nodegraph::GraphEdge& wire,
                                                   Vec2 graphPoint, uint32 user) noexcept;
    // 노드·핀 오른쪽 클릭의 선택 규칙이다(노드가 선택에 없으면 그 노드 하나 — UE SGraphPanel).
    void SelectForContextMenu(Guid node) noexcept;
    void SelectCommentForContextMenu(Guid comment) noexcept;
    // 문맥 메뉴 대상(노드, kind가 Pin이면 그 방향의 핀)이 지금 그래프에 있는지 본다. 없으면 원인을
    // Warning으로 남긴다(NotReady·NotFound·읽기 오류).
    Result<void> CheckContextTarget(GraphContextMenuKind kind, const GraphPinRef& pin) noexcept;
    // 선택 노드 상자에 맞춘 보기다. 측정한 노드가 없으면 없다.
    Optional<GraphViewTransform> ComputeSelectionFit(Vec2 size) noexcept;
    // target(노드나 주석)의 상자를 가운데에 둔다(상자나 크기가 없으면 다음 배치에서).
    void CenterOn(Guid target, const Optional<Box2<float>>& bounds) noexcept;
    // 배치 전에 부른 JumpToNode·ShowComment를 측정 뒤 옮긴다(Arrange — size는 패널 크기).
    void ApplyPendingJump(Vec2 size) noexcept;
    // 문맥 메뉴 편집 명령을 Execute 하나로 보낸다(빈 목록 false, 실패 Warning).
    bool RunContextCommand(const nodegraph::GraphCommandList& list, const Text& title) noexcept;
    // 문맥 메뉴 편집 명령을 낼 수 있는지다(없으면 Info).
    bool ContextEditable() const noexcept;
    // button을 누를 수 있는지다(화살표는 열린·쓸 수 있는 모델, 눈은 처리기 — 로그 없음).
    bool ButtonUsable(GraphNodeButton button) const noexcept;
    // node의 button을 눌렀다 놓은 일을 한다.
    void PressButton(Guid node, GraphNodeButton button, uint32 user) noexcept;
    // 편집기가 둔 단추를 누른 일이다(처리기를 부르거나 메뉴를 연다).
    void PressControl(Guid node, GraphNodeButton button, uint32 user) noexcept;
    // contextButton_의 메뉴다.
    Result<SharedPtr<ui::Element>> MakeControlMenu(ui::MenuBuilder& menu) noexcept;
    // 패널 점 local이 node의 button 위인지다.
    bool ButtonUnder(Vec2 local, Guid node, GraphNodeButton button) const noexcept;
    // fold를 펼치거나 접는다(shown이 없으면 문서 배치 값을 뒤집는다 — SetAdvancedPinsShown 규칙).
    bool ChangeFold(Guid node, GraphNodeButton fold, const Optional<bool>& shown) noexcept;
    // node 배치의 사본을 change가 바꾸면 그 값으로 SetLayout 하나를 보낸다. change는 편집 제목을
    // 준다(바꿀 것이 없으면 빈 값 — 그때 false).
    using NodeLayoutChange = Delegate<Optional<TextLiteral>(nodegraph::NodeLayout&)>;
    bool ChangeNodeLayout(Guid node, const NodeLayoutChange& change) noexcept;
    // 단추 바탕을 node의 button 하나에 건다(이전 것은 Normal로 — 없는 노드나 Normal이면 지운다).
    // 누를 수 없는 단추(ButtonUsable 거짓)에는 바탕을 걸지 않는다.
    void SetButtonLook(const Optional<Guid>& node, GraphNodeButton button,
                       GraphAdvancedArrowState state) noexcept;
    void ClearButtonLook() noexcept {
        SetButtonLook({}, GraphNodeButton::AdvancedPins, GraphAdvancedArrowState::Normal);
    }

    // 펼친 노드의 본문을 채우거나 뗀다(FillNode — 실패는 Warning, 자리는 빈 채다).
    void FillNodeBody(Guid node, bool shown, GraphNodeElement& element) noexcept;
    // 실행 칸의 내용을 채우거나 뗀다(규칙은 FillNodeBody와 같다).
    void FillNodeLiveContent(Guid node, bool shown, GraphNodeElement& element) noexcept;
    // 노드 Element를 다시 채우거나 만든 뒤 화살표 줄 바탕을 맞춘다. 다시 채우지 않은 Element의
    // 바탕은 둔다. 다시 채운 Element는 줄이 옮겨졌을 수 있어 hover를 지우고(다음 포인터 이동이 다시
    // 건다), 누르는 중의 Pressed만 되건다.
    void RestoreButtonLook() noexcept;
    // 메뉴 항목을 실행한다(메뉴를 닫고 명령을 만들어 Execute — 실패는 Warning).
    void ChooseAction(const nodegraph::GraphActionEntry& entry) noexcept;
    // entry를 point에 만들고 끈 핀과 이은 뒤 그 노드만 고른다(undo 하나 — 메뉴와 팔레트가 함께
    // 쓴다). 만들었으면 참이고, 실패는 Warning이다.
    bool PlaceAction(const nodegraph::GraphActionEntry& entry, Vec2 point,
                     Span<const GraphPinRef> fromPins, uint32 user) noexcept;
    // entry를 point에 만들고 fromPins와 잇는 명령을 list에 담는다. 실패는 Warning과 거짓이다.
    bool BuildPlaceCommands(const SharedPtr<GraphViewModel>& model,
                            const nodegraph::GraphActionEntry& entry, Vec2 point,
                            Span<const GraphPinRef> fromPins,
                            nodegraph::GraphCommandList& list) noexcept;

    // 키로 만들기다(GraphCanvasKeys.cpp — 11.4.13절 GD-V106).
    //
    // 누르고 있는 키 조합을 적고 지운다.
    void TrackNodeKey(const ui::KeyEvent& key) noexcept;
    void ForgetNodeKey(uint32 user) noexcept;
    // 문턱 안에서 뗀 클릭이 노드를 만드는 키를 누른 채였으면 local에 만들고 참이다.
    bool PlaceNodeByClick(Vec2 local, uint32 user) noexcept;
    // 핀 하나에서 선을 끄는 중이고 누른 키에 항목이 있으면 만들고 잇는다(참이면 끌기가 끝났거나
    // 재경유에서 이어진다).
    bool PlaceNodeOnWire(const ui::KeyEvent& key) noexcept;
    // entry를 만들어 from과 잇고, 이어진 핀이 point에 오게 옮긴다(undo 하나). 돌려주는 값은 새
    // 노드다(실패는 로그와 0).
    Guid PlaceActionOnPin(const SharedPtr<GraphViewModel>& model,
                          const nodegraph::GraphActionEntry& entry, Vec2 point,
                          const GraphPinRef& from) noexcept;
    // 열어 둔 bracket 안의 새 노드를 pin이 point에 오게 옮긴다(격자 맞춤 — 실패는 Warning).
    void MovePinTo(const SharedPtr<GraphViewModel>& model, const GraphPinRef& pin,
                   Vec2 point) noexcept;

    // 편집 명령(NG5f1)의 도움 함수다(GraphCanvasEdit.cpp).
    //
    // 선택 노드 가운데 지울 수 있는 것(등록 종류는 CanDelete, 자리 노드는 지운다)을 그래프 순서로
    // out 끝에 더한다(모델이 있어야 한다). 오류: 모델 읽기·할당 실패.
    Result<void> CollectDeletableSelection(Array<Guid>& out) const noexcept;
    // 모델이 편집 가능하고 EditBusy가 아닌지다.
    bool EditIdle() const noexcept;
    // 선택에 copyable(복제할 수 있는) 노드, cuttable(복제할 수 있고 지울 수 있는) 노드,
    // deletable(지울 수 있는) 노드가 있는지 본다(읽기 실패는 모두 거짓).
    void ScanSelection(bool& copyable, bool& cuttable, bool& deletable) const noexcept;
    // 명령을 낼 수 있는지 보고 아니면 Info를 남긴다(action은 로그의 동작 이름). clipboard면 text
    // 문맥도 본다.
    bool EditReady(StringView action, bool needsEdit, bool clipboard) const noexcept;
    // EditReady가 거짓일 때의 결과다(모델 없음 Failed·NotReady, 읽기 전용·몸짓 중 Rejected).
    GraphEditResult RefusedEdit() const noexcept;
    // 정리 명령 앞 단계다(EditReady — 비면 계속한다).
    Optional<GraphEditResult> ArrangeGate(StringView action) const noexcept;
    // 그래프 순서의 선택 노드다(그래프가 없으면 빈 목록).
    Result<void> CollectSelectedInGraph(const nodegraph::Graph& graph,
                                        Array<Guid>& out) const noexcept;
    // ids 노드의 배치 입력이다: 위치는 모델 배치(앞 명령 결과가 아직 요소에 닿지 않았어도
    // 맞다), 크기는 노드 요소 측정이다. 측정 전 노드나 다시 만들 노드가 있으면 Warning과
    // NotReady다.
    Result<void> CollectArrangeNodes(const GraphViewRead& read, Span<const Guid> ids,
                                     Array<nodegraph::ArrangeNode>& out) const noexcept;
    // 연결선 끝점 높이로 배치 연결을 만든다(끝 핀 줄이 없어 그려지지 않는 연결은 false).
    bool MakeArrangeLink(const nodegraph::GraphEdge& edge,
                         nodegraph::ArrangeLink& out) const noexcept;
    // 두 끝이 모두 ids인 그려지는 연결이다(그래프 간선 순서).
    Result<void> CollectArrangeLinks(const nodegraph::Graph& graph, Span<const Guid> ids,
                                     Array<nodegraph::ArrangeLink>& out) const noexcept;
    // 마우스 아래 핀 대체 연결이다(재경유 핀 제외, 연결이 정확히 하나 — 없으면 비었다).
    Optional<nodegraph::GraphEdge>
    HoveredStraightenEdge(const GraphViewRead& read, const nodegraph::Graph& graph) const noexcept;
    // 노드 자리, 주석 자리(문서 차례), 주석 상자(자리와 크기)를 명령 목록 하나로 실행한다(모두
    // 비었으면 빈 성공).
    GraphEditResult ApplyArranged(Span<const nodegraph::ArrangedPosition> nodes,
                                  Span<const DragNode> commentPlaces,
                                  Span<const GraphBoxItem> commentBoxes, const Text& title,
                                  StringView action) noexcept;
    // 주석의 자리와 크기를 바꾸는 명령을 list에 더한다.
    Result<void> AppendCommentBoxes(const GraphViewRead& read, Span<const GraphBoxItem> comments,
                                    nodegraph::GraphCommandList& list) noexcept;
    // 자동 배치할 노드다(그래프 순서): 고른 노드와 고른 주석 안의 노드(Group Mode와 상관없이), 고른
    // 것이 없으면 모두다.
    Result<void> CollectAutoArrangeNodes(const GraphViewRead& read, const nodegraph::Graph& graph,
                                         Array<Guid>& out) const noexcept;
    // 고른 것을 정리할 묶음으로 나눈다(GD-V99). outNodes·outComments는 그래프의 모든 상자다.
    Result<void> CollectArrangeGroups(const GraphViewRead& read, const nodegraph::Graph& graph,
                                      Array<GraphBoxItem>& outNodes,
                                      Array<GraphBoxItem>& outComments,
                                      GraphArrangeGroups& out) const noexcept;
    // 고른 것 가운데 스스로 자리를 정하는 노드와 주석의 수다(읽지 못하면 0).
    usize ArrangeItemCount() const noexcept;
    // 선택한 노드·주석의 정렬·분배·쌓기 공통 실행이다(주석은 안의 것을 데리고 간다 — GD-V99).
    GraphEditResult ArrangeSelected(StringView action, usize minimum, const Text& title,
                                    nodegraph::GraphAlignment alignment, Optional<Guid> cardinal,
                                    Optional<nodegraph::GraphAxis> distribute,
                                    Optional<nodegraph::GraphAxis> stack) noexcept;
    // 상하류 선택 공통이다(direction은 따라갈 핀 방향).
    bool SelectConnectedNodes(nodegraph::PinDirection direction) noexcept;
    // 선택 노드 사이 연결이 있거나 마우스 아래 핀 대체가 되는지다.
    bool HasStraightenTarget() const noexcept;
    // GraphEditor 목록에 그래프 이동 명령을 매핑한다(셋에 없으면 Warning).
    Result<void> MapNavigationCommands(const ui::CommandSet& graphEditor,
                                       ui::CommandList& list) noexcept;
    // 이동 키와 단추를 캔버스가 받는지다. 갈 곳이 있는지는 보지 않는다.
    bool TakesNavigation() const noexcept;
    // where로 갈 수 있는지 처리기에 묻는다.
    bool CanNavigate(GraphNavigation where) const noexcept;
    // 보일 그래프를 바꾸고 cause로 알린다(SetGraph의 본체).
    Result<void> SwitchGraph(Guid graph, GraphSwitchCause cause) noexcept;
    // 팝업 자리를 열어 준비한 내용(popupContent_나 popupFill_)을 보인다.
    Result<void> OpenPopupAnchor(Vec2 graphPoint, Delegate<void()>&& onClosed, uint32 user,
                                 ui::FocusCause cause) noexcept;
    // GraphEditor 목록에 보기 북마크 명령을 매핑한다(셋에 없으면 Warning).
    Result<void> MapQuickJumpCommands(const ui::CommandSet& graphEditor,
                                      ui::CommandList& list) noexcept;
    bool ExecuteQuickJumpEdit(const nodegraph::GraphCommandList& list, const Text& title) noexcept;
    // GraphEditor 목록에 정리 명령을 매핑한다(셋에 없는 명령은 Warning).
    Result<void> MapArrangeCommands(const ui::CommandSet& graphEditor,
                                    ui::CommandList& list) noexcept;
    // 노드 메뉴의 상하류 선택 항목(General)과 Alignment 하위 메뉴·Auto Arrange(Organization)다.
    void AddSelectConnectedEntries(ui::MenuBuilder& menu) noexcept;
    void AddArrangeEntries(ui::MenuBuilder& menu) noexcept;
    // 접기와 펼치기다(GraphCanvasFold.cpp). 모으는 것은 접을 노드(위에서 아래로, 높이가 같으면
    // 오른쪽 먼저 — UE)와 고른 접힌 노드다. 오류: 읽기·할당 실패.
    Result<void> CollectCollapsible(const GraphViewRead& read, Array<Guid>& out) const noexcept;
    Result<void> CollectCollapsed(Array<Guid>& out) const noexcept;
    Result<void> MapFoldCommands(const ui::CommandSet& graphEditor, ui::CommandList& list) noexcept;
    void AddFoldEntries(ui::MenuBuilder& menu) noexcept;
    // 핀 메뉴 "Straighten Connection..." 하위 메뉴다(연결이 있고 편집할 수 있을 때).
    void AddStraightenPinEntries(ui::MenuBuilder& menu) noexcept;
    // 선택을 조각으로 담는다(담을 노드가 없으면 false·로그 없음, 실패는 Warning과 false).
    bool CaptureSelection(nodegraph::GraphFragment& fragment) noexcept;
    // graph의 노드 가운데 복제할 수 있는 nodes와 주석 comments를 조각으로 만든다(없으면 거짓).
    bool CaptureNodes(Guid graph, const OrderedSet<Guid>& nodes, Span<const Guid> comments,
                      nodegraph::GraphFragment& fragment) noexcept;
    // 놓을 자리다. 받을 수 없으면(노드 몸통·읽기 전용·모델 없음) 없다.
    Optional<GraphDropSpot> DropSpotAt(const ui::DragEvent& event,
                                       bool takesNodes = false) const noexcept;
    // 팔레트에서 끈 노드 항목의 판정과 놓기다.
    ui::DragOverReply OnActionDragOver(GraphActionDragOperation& drag,
                                       const ui::DragEvent& event) noexcept;
    bool OnActionDrop(const GraphActionDragOperation& drag, const ui::DragEvent& event) noexcept;
    // entry를 spot에 놓을 수 있는지다(모델이 있어야 한다).
    Result<nodegraph::GraphActionBlock> CheckActionAt(const nodegraph::GraphActionEntry& entry,
                                                      const GraphDropSpot& spot) noexcept;
    // 조각을 클립보드에 쓴다(실패는 Warning과 false).
    bool WriteFragment(const nodegraph::GraphFragment& fragment) noexcept;
    // 클립보드 글을 조각으로 읽는다(조각이 아니면 Info, 읽기 실패는 Warning — 둘 다 false).
    bool ReadFragment(nodegraph::GraphFragment& fragment) noexcept;
    // 조각을 graphPoint에 붙인다(title — 제목, 성공하면 붙인 노드 선택).
    bool PasteFragment(const nodegraph::GraphFragment& fragment, Vec2 graphPoint,
                       const Text& title) noexcept;
    // 클립보드 함수다(문맥의 함수, null이면 OS 클립보드).
    ui::Platform ClipboardPlatform() const noexcept;

    // 창 좌표 점의 로컬 좌표다(역변환이 없으면 비어 있다).
    Optional<Vec2> Local(Vec2 windowPoint) const noexcept;
    bool ControlDown(uint32 user) const noexcept;
    bool ShiftDown(uint32 user) const noexcept;
    bool AltDown(uint32 user) const noexcept;
    // 확대 글과 읽기 전용 글을 지금 보기와 모델에 맞춘다(배치가 덧층을 놓기 전에 부른다).
    void SyncStateTexts() noexcept;
    // 보기가 바뀌었다 — 다시 배치·그리고 알린다.
    void ViewChanged() noexcept;
    // 지금 그래프가 문서에 없으면 부모·주 그래프로 옮긴다(배치에서 — 통지 콜백 안에서 읽지 않는다).
    void ResolveGraph() noexcept;
    // size 패널에 지금 그래프 전체가 보이는 보기다(상자가 없으면 비었다).
    Optional<GraphViewTransform> ComputeFit(Vec2 size) noexcept;
    // 지금 그래프의 노드·주석 상자를 모은다(그래프 좌표).
    Result<void> CollectBoxes(Array<Box2<float>>& out) noexcept;

    // 노드를 다음 배치에서 전부 다시 만든다.
    void RequestNodeRebuild() noexcept;
    // 노드 하나를 다음 배치에서 다시 본다(flags는 cpp의 dirty 표지).
    void MarkNodeDirty(Guid node, uint8 flags) noexcept;
    // 지금 노드를 모두 이번 맞추기에서 다시 채우게 한다(배치 안 — SyncNodes).
    void MarkAllNodesDirty() noexcept;
    // 모은 노드 변경을 반영한다(배치에서 — 읽기 한 번).
    void SyncNodes() noexcept;
    Result<void> RebuildNodes(const GraphViewRead& read, const nodegraph::Graph& graph) noexcept;
    Result<void> ApplyDirtyNodes(const GraphViewRead& read, const nodegraph::Graph& graph) noexcept;
    // 간선 하나의 더하기·빼기를 모은다(상한을 넘으면 전부 다시 만든다).
    void RecordEdge(const nodegraph::GraphChange& change, bool added) noexcept;
    // 모은 간선 더하기·빼기를 인접 표에 반영한다.
    Result<void> ApplyEdgeOps() noexcept;
    // 노드 하나를 다시 채운다. 내용 계산 실패(할당·NamePool)는 오류로 올려 전부 다시 만들게 하고,
    // 레이블 셰이핑 실패는 Warning 로그만 남긴다(내용·적중 id는 채워진 채다).
    Result<void> FillNode(const GraphViewRead& read, const nodegraph::Graph& graph,
                          const nodegraph::GraphNode& node, const nodegraph::NodeLayout* layout,
                          NodeEntry& entry) noexcept;
    // hover 핀이 다시 채운 노드에 아직 보이는지 본다(사라졌으면 지운다).
    // hover 핀·연결선이 사라졌으면 지우고 강조 대상을 다시 정한다.
    void ValidateHover() noexcept;
    // hover 핀·연결선을 바꾸고 연결선 층 강조 대상을 정한다(핀은 연결이 있을 때만 — GD-V15).
    void SetHover(const Optional<GraphPinRef>& pin,
                  const Optional<nodegraph::GraphEdge>& wire) noexcept;
    // hover 핀이나 연결선의 툴팁을 달거나 뗀다(GraphCanvasActivity.cpp). hover가 바뀔 때 부른다.
    void UpdateToolTip() noexcept;
    // 연결선 툴팁의 두 끝이다(11.4.15절 GD-V132). 끝 핀이 없으면 거짓이다.
    bool HoveredWireEnds(PinSlot& from, PinSlot& to) const noexcept;
    // 그 글이다(접근성 설명 — 줄마다 노드 제목이나 핀 이름).
    // 노드 툴팁이다(GraphCanvasNodeToolTip.cpp — 11.4.23절 GD-V174).
    // 지금 올린 것이 노드 툴팁을 띄울 자리인가다.
    bool OffersNodeToolTip() const noexcept;
    // 올린 노드가 바뀌었다. 노드 툴팁만 맞추고 떠 있는 핀 툴팁은 건드리지 않는다.
    void FollowNodeToolTip() noexcept;
    // 노드 툴팁을 달았으면 닫고 늦춤부터 다시 기다린다.
    void RestartNodeToolTip() noexcept;
    // 떠 있는 작은 그림에서 모델과 처리기를 뗀다.
    void ClearNodeThumbnail() noexcept;
    Result<SharedPtr<ui::Element>> MakeNodeToolTip() noexcept;
    Result<void> DescribeHoveredNode(GraphNodeToolTip& out) noexcept;
    Result<SharedPtr<GraphThumbnail>> MakeNodeThumbnail(const GraphNodeToolTip& content) noexcept;
    Text HoveredWireToolTip() const noexcept;
    Result<SharedPtr<ui::Element>> MakeWireToolTip() noexcept;
    // 포인터 아래 핀의 툴팁 글이다(없으면 빈 Text).
    Text HoveredPinToolTip() const noexcept;
    Result<SharedPtr<ui::Element>> MakePinToolTip() noexcept;
    // hover 노드를 바꾸고 이전·새 노드 Element의 hover 테두리를 맞춘다(없는 노드면 지운다).
    void SetHoverNode(const Optional<Guid>& node) noexcept;
    PinSlot FindPinSlot(const GraphPinRef& pin) const noexcept;

    // 재경유 점이다(11.4.15절 NG6c1 — GraphCanvasReroute.cpp).
    // 점으로 그리는 재경유면 그 Element, 아니면 null이다.
    const GraphNodeElement* RerouteDot(Guid node) const noexcept;

    // 테두리 노드다(GraphCanvasBorder.cpp — 11.4.23절 GD-V168).
    // node가 테두리 노드면 그 Element다(아니면 nullptr).
    const GraphNodeElement* BorderNode(Guid node) const noexcept;
    // 테두리 노드의 direction 쪽 핀이다(테두리 노드가 아니거나 그쪽 핀이 없으면 비었다).
    Optional<GraphPinRef> BorderPin(Guid node, nodegraph::PinDirection direction) const noexcept;
    // 노드 로컬 점이 테두리면 hit을 출력 핀으로 바꾼다. hit은 노드로 들어온다.
    void HitTestBorder(const GraphNodeElement& node, Vec2 local, GraphHit& hit) const noexcept;
    // 테두리의 적중을 본문의 것으로 바꾼다. 다른 적중은 그대로다.
    GraphHit BorderAsNode(GraphHit hit) const noexcept;
    // 테두리의 누름이다. 끌면 이을 누름을 시작했으면 참이다. 본문처럼 다룰 누름이면 hit을 노드로
    // 바꾸고 거짓이다.
    bool PressBorder(const ui::PointerEvent& event, GraphHit& hit) noexcept;
    // 문턱을 넘은 끌기다. 누른 테두리에서 연결 drag를 시작한다(시작하지 못하면 Ended).
    void StartBorderConnect(Vec2 local) noexcept;
    // 다시 잇기다(GraphCanvasRelink.cpp — 11.4.23절 GD-V173).
    // 점에서 잡을 수 있는 가장 가까운 화살표 끝을 hit에 채운다(없으면 거짓이고 hit은 그대로다).
    bool HitTestArrowEnds(Vec2 graphPoint, GraphHit& hit) const noexcept;
    // 손잡이를 보일 끝을 바꾼다.
    void SetHoverArrowEnd(const Optional<GraphArrowEnd>& end) noexcept;
    // 화살표 끝의 누름이다. 다시 잇기를 시작했으면 참이고, 다른 누름으로 다룰 것이면 거짓이다.
    bool PressArrowEnd(const ui::PointerEvent& event, const GraphArrowEnd& end,
                       Vec2 local) noexcept;
    // 점 아래에서 새 끝이 될 핀이다.
    Optional<GraphPinRef> RelinkTargetAt(Vec2 local) const noexcept;
    void MoveRelink(Vec2 local) noexcept;
    // target으로 옮길 수 있는지 정하고 보일 줄을 lines에 더한다.
    void CheckRelinkTarget(const GraphPinRef& target, Array<GraphConnectLine>& lines) noexcept;
    // 놓는다. 옮길 수 있으면 실행 취소 하나로 옮긴다.
    void EndRelink(Vec2 local) noexcept;
    void DiscardRelink() noexcept;
    // 옮긴 뒤의 화살표와 피드백의 자리를 정한다(배치에서).
    void PlaceRelinkPreview() noexcept;
    // 연결 drag가 node의 핀에서 시작했는가다.
    bool StartsConnect(Guid node) const noexcept;
    // 연결 drag의 상대가 될 핀이 없는 테두리 노드 위인가다. 놓아도 빈 곳이 아니라 아무 일이 없다.
    bool RefusesConnect(const GraphHit& hit) const noexcept;
    // 연결 drag에서 이을 수 없는 테두리 노드를 흐리게 한다.
    void ApplyBorderDim(const nodegraph::GraphReadView& view, GraphNodeElement& element) noexcept;
    // 관련 없는 노드, 이을 수 없는 노드, 돌지 않는 노드의 흐림 가운데 가장 낮은 투명도다. 노드의
    // 투명도는 여기서만 정한다.
    float NodeOpacity(Guid node, const NodeEntry& entry) const noexcept;
    // NodeOpacity를 노드와 그 글에 준다.
    void ApplyNodeOpacity(Guid node, NodeEntry& entry) noexcept;
    // 상태를 노드에 준다. 글의 번호가 바뀌었으면 참이다.
    bool ApplyNodeActivity(Guid node, const GraphNodeActivity& activity, NodeEntry& entry) noexcept;
    // 화살표 하나의 세기다(연결 노드들의 상태에서).
    float ArrowActivity(const GraphArrowEntry& arrow) const noexcept;
    // 화살표마다의 세기를 다시 정하고 바뀌었으면 다시 그린다.
    void RefreshArrowActivity() noexcept;
    // 화면 둘레의 노드 위에 글을 놓는다(배치에서, 노드를 놓은 뒤).
    Result<void> PlaceCaptions(const ui::Geometry& geometry) noexcept;

    // 노드의 표시다(GraphCanvasNodeMarks.cpp — 11.4.25절 GD-V184).
    // 패널 점 위의 표시의 노드다. 연결이나 에셋을 끌어 놓을 자리에는 쓰지 않는다.
    Optional<Guid> NodeMarkAt(Vec2 panelPoint) const noexcept;
    // 올린 표시를 바꾸고 툴팁을 맞춘다. 노드의 hover는 SetHoverNode가 따로 바꾼다.
    void SetHoverNodeMark(const Optional<Guid>& node) noexcept;
    Text HoveredNodeMarkToolTip() const noexcept;
    Result<SharedPtr<ui::Element>> MakeNodeMarkToolTip() noexcept;
    ui::PointerReply PressNodeMark(const ui::PointerEvent& event, Guid node) noexcept;
    void EndNodeMarkPress(const ui::PointerEvent& event) noexcept;
    // 표시를 누르고 있으면 버린다. 버튼을 떼도 아무 일이 없다.
    void DropNodeMarkPress() noexcept;
    // node의 표시다. 다시 물을 때가 되었으면 묻는다.
    GraphNodeMark NodeMarkOf(Guid node, NodeEntry& entry) noexcept;
    // 화면 둘레의 노드의 표시를 놓는다(배치에서, 노드를 놓은 뒤).
    Result<void> PlaceNodeMarks(const ui::Geometry& geometry) noexcept;
    // 시작 핀 가운데 하나라도 pin에 이을 수 있는가다. 판정하지 못하면 참이다(놓을 때 다시 본다).
    bool AcceptsConnect(const nodegraph::GraphReadView& view, const GraphPinRef& pin) noexcept;
    // 재경유 점의 direction 쪽 핀이다(점이 아니면 비었다).
    Optional<GraphPinRef> ReroutePin(Guid node, nodegraph::PinDirection direction) const noexcept;
    // 재경유 사슬을 거슬러 처음 나온 재경유 아닌 출력 핀이다(들어오는 연결이 없으면 비었다).
    PinSlot ResolveRerouteSource(Guid reroute) const noexcept;
    // pin과 재경유를 거쳐 이어진 핀을 out에 채운다(연결이 없으면 비운다 — GD-V126). 오류: 할당
    // 실패.
    Result<void> CollectEmphasisPins(const GraphPinRef& pin,
                                     Array<GraphPinRef>& out) const noexcept;
    // 재경유 하나가 거꾸로 흐르는지 정한다(핀 자리가 정해진 뒤 — GD-V123). 바뀌었으면 참이다.
    // 재경유 점이 아니면 거짓이다.
    bool PlaceReroute(Guid node) noexcept;
    bool RerouteReversed(Guid node) const noexcept;
    // edges의 건너편 핀(side 방향) 자리의 x 평균이다(그래프 좌표, 자리를 아는 핀이 없으면 비었다).
    Optional<float> AverageEndpointX(Span<const nodegraph::GraphEdge> edges,
                                     nodegraph::PinDirection side) const noexcept;
    // 연결 drag가 재경유 점에서 시작했으면 커서(패널)와 그 아래 적중으로 시작 핀을 다시 고른다
    // (GD-V124). 바뀌었으면 참이다.
    bool UpdateRerouteStart(Vec2 local, const GraphHit& hit) noexcept;
    // 연결 drag의 대상 핀이다. 재경유 점이면 시작 핀과 반대 방향의 핀, 시작한 점 자신이면 시작
    // 핀이다. 핀이 아니면 비었다.
    Optional<GraphPinRef> ResolveConnectTarget(const GraphHit& hit) const noexcept;
    // 편집기가 숨긴 연결 있는 핀인지다.
    bool PinHidden(const GraphPinRef& pin) const noexcept;
    // 핀의 연결선 끝점이다(그래프 좌표, 핀이나 자리를 모르면 비었다).
    Optional<Vec2> PinGraphEndpoint(const GraphPinRef& pin) const noexcept;

    // 바뀐 연결선만 다시 정한다(11.4.16절 GD-V137).
    //
    // node에 닿은 연결선의 끝점(또는 색과 두께)을 다음에 다시 정하게 한다. 담지 못하면 전부 다시
    // 정한다.
    void MarkWiresStale(Guid node) noexcept;
    void MarkLooksStale(Guid node) noexcept;
    // 표시한 노드에 닿은 연결선의 색과 두께, 재경유 점의 색을 다시 정한다. 재경유 뒤로 이어진
    // 것까지다.
    void UpdateWireLooks() noexcept;
    void UpdateRerouteLook(Guid node) noexcept;
    void UpdateWireLook(const nodegraph::GraphEdge& edge) noexcept;
    // 표시한 노드에 닿은 연결선의 끝점을 다시 정한다. 이웃한 재경유의 흐르는 방향도 다시 정한다.
    void UpdateWirePlaces() noexcept;
    void UpdateWirePlace(const nodegraph::GraphEdge& edge) noexcept;
    // 화면에 걸친 연결선을 정한다(노드 층 배치 뒤). 오류: 할당 실패.
    Result<void> PlaceWires(Vec2 size) noexcept;
    // 화면에 걸친 노드 가운데 아직 정하지 않은 것의 핀 흐림을 정한다(GD-V140).
    void ApplyVisibleConnectDims() noexcept;
    void ClearNodes() noexcept;

    // 연결 노드와 화살표다(GraphCanvasLinks.cpp — 11.4.23절 GD-V169–GD-V172).
    //
    // 곡선 대신 화살표로 그리는 간선인가다.
    bool IsArrowEdge(const nodegraph::GraphEdge& edge) const noexcept;
    // 고른 노드 가운데 자리를 옮길 수 있는 것(연결 노드가 아닌 것)의 수와 목록(그래프 순서)이다.
    usize PlacedSelectionCount() const noexcept;
    Result<void> CollectPlacedSelection(const nodegraph::Graph& graph,
                                        Array<Guid>& out) const noexcept;
    // 연결 노드마다 출발에서 도착으로 바로 이은 배치 연결을 out에 더한다(두 끝이 모두 ids일 때).
    Result<void> AppendLinkedArrangeLinks(const nodegraph::Graph& graph, Span<const Guid> ids,
                                          Array<nodegraph::ArrangeLink>& out) const noexcept;
    // 화살표의 묶음을 지금 노드로 다시 만든다. 오류: 할당 실패(일부만 있다).
    Result<void> BuildArrows() noexcept;
    // 화살표 하나와 그 연결 노드의 자리를 두 끝 상자에서 계산한다.
    void PlaceArrow(GraphArrowEntry& arrow) noexcept;
    // 바뀐 화살표의 자리와 모양을 정한다(배치에서 — 노드를 잰 바로 뒤, 보기를 정하기 앞).
    void PlaceLinks() noexcept;
    // 올린 것, 고른 것, 흐린 것이 바뀌었다. 다음 배치에서 화살표의 모양을 다시 정한다.
    void MarkArrowLooksStale() noexcept;
    void UpdateArrowLooks() noexcept;
    // 도메인이 준 함께 올릴 노드를 relatedNodes_에 담는다.
    void CollectRelatedToHover() noexcept;
    // 테두리 노드에서 잇는 중이면 화살표로 미리 보이고 참이다.
    bool PlaceArrowPreview() noexcept;
    // 주석 상자에 흐림을 맞춘다(노드는 채울 때 맞춘다).
    void ApplyCommentFade() noexcept;

    Allocator& allocator_;
    SharedPtr<ui::TextShaper> shaper_;
    SharedPtr<GraphCommentLayer> commentLayer_;
    SharedPtr<GraphWireLayer> wireLayer_;
    SharedPtr<GraphArrowLayer> arrowLayer_;
    SharedPtr<GraphNodeLayer> nodeLayer_;
    SharedPtr<GraphCaptionLayer> captionLayer_;
    SharedPtr<GraphNodeMarkLayer> nodeMarkLayer_;
    SharedPtr<GraphOverlayLayer> overlayLayer_;
    bool showsZoomText_ = true;
    bool showsReadOnlyText_ = true;
    // 읽기 전용 글을 보이기로 했는지다. 글을 만들지 못해도 참이라 배치마다 다시 만들지 않는다.
    bool readOnlyTextWanted_ = false;
    SharedPtr<const GraphVisualRegistry> visuals_;
    // visuals_가 없을 때 쓰는 빈 등록표다(공통 기본색).
    GraphVisualRegistry defaultVisuals_;
    GraphNodeStyle nodeStyle_;
    GraphPinVisibility pinVisibility_ = GraphPinVisibility::All;
    GraphWireShape wireShape_ = GraphWireShape::Curve;
    HashMap<Guid, DiagnosticMark> diagnostics_;
    HashMap<Guid, NestedIssues> nestedIssues_;
    // 진단이나 그래프 구조가 바뀌어 nestedIssues_를 다시 세어야 하는지다(다음 배치에서 센다).
    bool nestedIssuesPending_ = false;
    HashMap<Guid, NodeEntry> nodes_;
    // 다음 배치에서 볼 노드와 dirty 표지다.
    HashMap<Guid, uint8> dirtyNodes_;
    Array<PendingEdge> edgeOps_;
    // 핀 목록 실패 Error 로그를 이미 남긴 노드다(노드마다 한 번).
    HashMap<Guid, bool> loggedPinFailures_;
    // 핀이 등록한 꼴과 맞지 않아 Warning을 남긴 노드다.
    HashMap<Guid, bool> loggedFormMismatches_;
    bool nodeRebuildPending_ = false;
    // 닿은 연결선의 끝점, 색과 두께를 다시 정할 노드다. All은 목록을 담지 못했거나 모두 바뀌었다.
    Array<Guid> staleWireNodes_;
    Array<Guid> staleLookNodes_;
    bool staleWiresAll_ = false;
    bool staleLooksAll_ = false;
    // 화살표의 묶음(간선, 꼴, 차례)이나 모양(올림, 고름, 흐림)을 다시 정해야 한다.
    bool arrowsStale_ = false;
    bool arrowLooksStale_ = false;
    // 올린 노드와 함께 올린 모양인 노드다(presenter가 준 것).
    Array<Guid> relatedNodes_;
    // 끝점, 색과 두께를 다시 정한 연결선 수의 누계다(시험·진단).
    uint64 wirePlaceCount_ = 0;
    uint64 wireLookCount_ = 0;
    // 값 편집기가 보이는 상세 등급이었다(작아지는 순간에만 초점 있는 칸을 확정한다).
    bool pinEditorsShown_ = false;
    // 노드 Element를 만든 그래프다(graph_와 다르면 다음 배치에서 다시 만든다).
    Guid nodesGraph_;
    // 노드 Element를 만들 때 모델이 읽기 전용이었는지다.
    bool nodesReadOnly_ = false;
    uint64 nodeRebuildCount_ = 0;
    // 다음 배치에서 주석을 문서에 맞춘다. commentsGraph_는 마지막에 맞춘 그래프다.
    bool commentsPending_ = false;
    Guid commentsGraph_;
    Optional<GraphPinRef> hoveredPin_;
    SharedPtr<GraphPinPresenter> pinPresenter_;
    SharedPtr<GraphNodeBodySource> bodySource_;
    SharedPtr<GraphNodeActivitySource> activitySource_;
    SharedPtr<GraphNodeLiveContentSource> liveContentSource_;
    // 글이 있는 노드가 있었다(없으면 배치에서 찾지 않는다).
    bool hasCaptions_ = false;
    // 배치에서 다시 쓰는 목록이다.
    Array<Guid> captionNodes_;
    SharedPtr<GraphNodeMarkSource> nodeMarkSource_;
    // 표시를 다시 물을 때마다 커진다. 0은 묻지 않은 노드다.
    uint64 nodeMarkRevision_ = 1;
    Array<Guid> nodeMarkNodes_;
    Optional<Guid> hoveredNodeMark_;
    SharedPtr<GraphNodeControls> controls_;
    SharedPtr<GraphNodeInnerPins> innerPins_;
    PreviewNodeHandler onPreviewNode_;
    Guid previewedNode_{};
    // 흐리게 그리는 노드와 주석이다.
    HashSet<Guid> fadedItems_;
    // 비활성 노드처럼 그리는 노드다.
    HashSet<Guid> unusedNodes_;
    nodegraph::GraphNodePrepare prepareNode_{};
    // 다음 배치에서 처리기에 상태를 다시 묻는다.
    bool pinPresentationPending_ = false;
    // 처리기의 상태가 바뀌어 노드를 다시 채운다(머문 핀의 툴팁을 다시 정한다).
    bool pinPresentationChanged_ = false;
    // 노드 툴팁을 단 노드다.
    Optional<Guid> toolTipNode_;
    WeakPtr<GraphThumbnail> nodeThumbnail_;
    bool readOnly_ = false;
    PinToolTipSource pinToolTipSource_;
    // 마지막으로 만든 핀 툴팁의 레이블이다(닫혔으면 비었다).
    WeakPtr<ui::TextLabel> pinToolTipLabel_;
    // 그 레이블에 넣은 글이다.
    Text pinToolTipText_;
    Optional<nodegraph::GraphEdge> hoveredWire_;
    Optional<Guid> hoveredNode_;
    // 단추 바탕을 건 노드와 상태다(다시 채운 Element에 다시 건다).
    Optional<Guid> lookNode_;
    GraphNodeButton lookButton_ = GraphNodeButton::AdvancedPins;
    GraphAdvancedArrowState lookState_ = GraphAdvancedArrowState::Normal;
    // 노드를 채운 문서의 도메인이다(연결선 색·약화 비율 조회).
    Name nodesDomain_;
    SharedPtr<GraphViewModel> model_;
    Guid graph_;
    GraphViewTransform view_;
    // view_가 보이는 그래프다. 그래프를 바꾸고 아직 보기를 정하지 않았으면 graph_와 다르다.
    Guid viewGraph_;
    GraphViewStates states_;
    GraphCanvasStyle style_;
    Array<GraphGridLine> gridLines_;
    ViewChangedHandler onViewChanged_;
    ContextMenuHandler onContextMenu_;
    ExtendContextMenuHandler onExtendContextMenu_;
    // 크기가 정해지면 전체 보기를 한다(처음 보는 그래프).
    bool fitPending_ = false;
    // 배치 전에 부른 JumpToNode 대상이다(다음 배치에서 옮긴다 — 보기를 정하면 지운다).
    Optional<Guid> jumpPending_;
    // 배치 전에 부른 ShowNodes의 맞춤이다(다음 배치에서 선택에 맞춘다 — 보기를 정하면 지운다).
    bool fitSelectionPending_ = false;
    // 다음 배치에서 지금 그래프가 아직 있는지 본다(GraphRemoved·Reload).
    bool graphCheckPending_ = false;
    // 오른쪽 버튼 pan 상태다: 누른 그래프 점, 움직인 창 거리 합, 직전 창 위치.
    bool panning_ = false;
    Vec2 panGraphPoint_{};
    float panTravel_ = 0;
    // 확대로 쓴 이동량 가운데 아직 배율 단계가 되지 않은 나머지다(GD-V130).
    float panZoomTravel_ = 0;
    Vec2 panLastWindow_{};
    // 선택(NG5c)이다: 선택 집합, marquee 미리보기(previewActive_일 때 그린다), 알림.
    OrderedSet<Guid> selection_;
    OrderedSet<Guid> preview_;
    // 같은 규칙의 주석 선택과 미리보기다(GD-V89).
    OrderedSet<Guid> commentSelection_;
    OrderedSet<Guid> commentPreview_;
    bool previewActive_ = false;
    // 선택 그림을 켠 노드다(달라진 노드만 고친다 — 11.4.16절 GD-V139). 담지 못하면 lost이고 다음에
    // 모두 맞춘다.
    Array<Guid> shownSelection_;
    bool shownSelectionLost_ = false;
    SelectionChangedHandler onSelectionChanged_;
    NodeDoubleClickedHandler onNodeDoubleClicked_;
    GraphSwitchedHandler onGraphSwitched_;
    Delegate<void()> onFocusEntered_;
    NavigateHandler onNavigate_;
    CanNavigateHandler canNavigate_;
    Delegate<void()> onPresentationChanged_;
    // 왼쪽 버튼 몸짓 상태다: 누를 때 수식키, 누른 노드와 잡은 자리(그래프 점 − 노드 위치), 움직인
    // 창 거리 합(GD-V21), 직전 창 위치, marquee 두 끝(그래프 좌표), drag 노드와 적용한 차.
    LeftGesture leftGesture_ = LeftGesture::None;
    bool pressControl_ = false;
    bool pressShift_ = false;
    bool pressAlt_ = false;
    ui::PointerSource pressSource_ = ui::PointerSource::Mouse;
    uint32 pressUser_ = 0;
    uint32 pressPointer_ = 0;
    // 이 몸짓에서 이동 실패 Warning을 이미 남겼다.
    bool dragWarned_ = false;
    // 누른 노드다. pressIsComment_면 주석이다.
    Guid pressNode_;
    // 누른 단추다(ButtonPress).
    GraphNodeButton pressButton_ = GraphNodeButton::AdvancedPins;
    bool pressIsComment_ = false;
    Vec2 grabOffset_{};
    float leftTravel_ = 0;
    Vec2 leftLastWindow_{};
    Vec2 marqueeStart_{};
    Vec2 marqueeEnd_{};
    Array<DragNode> dragNodes_;
    Array<DragNode> dragComments_;
    // 크기를 바꾸는 가장자리, 누를 때의 상자, 마지막으로 반영한 상자다(잡은 점은 grabOffset_).
    GraphCommentZone resizeZone_ = GraphCommentZone::None;
    Box2<float> resizeStart_{};
    Box2<float> resizeBox_{};
    // 주석 이름 칸이다. 처음 쓸 때 만들어 다시 쓴다. renameComment_가 0이면 닫혀 있다.
    SharedPtr<ui::EditableTextBox> renameBox_;
    Guid renameComment_;
    uint32 renameUser_ = 0;
    float renameFontSize_ = 1.0f;
    // 칸을 열 때의 글이다. 그대로면 넣지 않는다.
    String renameText_;
    // 칸을 연 키의 글자가 아직 올 수 있는지다(ReadGraphRenameKey가 버린다).
    bool renameSwallowText_ = false;
    // 노드 이름 칸이다. 주석의 칸과 함께 열리지 않으므로 사용자·글자 크기·위 표지를 함께 쓴다.
    SharedPtr<ui::EditableTextBox> nodeRenameBox_;
    Guid renameNode_;
    // 제목 글자를 다시 누른 뒤 이름 칸을 열 때까지의 기다림이다(없으면 비었다).
    SharedPtr<ui::UiTimer> renameTimer_;
    Guid timedRenameNode_;
    uint32 timedRenameUser_ = 0;
    Vec2 dragAnchorStart_{};
    Vec2 dragDelta_{};
    // 누른 자리의 연결선이다(자르기·Shift 클릭 — GD-V128·GD-V129).
    Optional<GraphHit> pressWire_;
    // 자르기 선의 두 끝이다(그래프 좌표).
    Vec2 sliceStart_{};
    Vec2 sliceEnd_{};
    // Shift로 누른 핀, 표시한 핀, 표시한 핀과 이을 수 있는지 보이는 상대 핀이다(GD-V129).
    GraphPinRef pressPin_;
    Optional<GraphPinRef> markedPin_;
    Optional<GraphPinRef> markTarget_;
    // 배치에서 markTarget_을 다시 판정한다.
    bool markStale_ = false;
    // 바탕을 건 핀이다(올라간 핀, 표시한 핀).
    Optional<GraphPinRef> cueHovered_;
    Optional<GraphPinRef> cueMarked_;
    // 연결 drag(NG5d1)다: 시작 핀, 커서(패널 좌표), 대상 핀과 그 판정(시작 핀 순서 — 시작 핀
    // 자신은 건너뜀), 피드백 문구(GraphConnectMessage 값), 바깥 변경 표지, drop 처리기.
    Array<GraphPinRef> connectPins_;
    Vec2 connectCursor_{};
    Optional<GraphPinRef> connectTarget_;
    Array<nodegraph::ConnectCheck> connectChecks_;
    Array<uint8> connectMessages_;
    Optional<RelinkDrag> relink_;
    // connectMessages_와 같은 차례의 표시 문구다(도메인 사유는 schema 문구 원문 — GD-V50).
    Array<Text> connectTexts_;
    bool connectStale_ = false;
    // 이을 핀이 없는 테두리 노드 위다(RefusesConnect — 새 노드 안내를 보이지 않는다).
    bool connectRefused_ = false;
    // 연결 drag가 옮기기 bracket을 쥐었다(놓으면 commit, 그 밖의 끝은 되돌림 — GD-V41·GD-V42).
    bool connectMove_ = false;
    // 옮기기를 시작한 누른 핀이다(연결선 옮기기는 비었다 — 그대로 놓으면 되돌림, GD-V41).
    Optional<GraphPinRef> connectMovePin_;
    // 재경유 점에서 시작한 drag의 노드와 누른 자리(그래프)다(GD-V124 — 끄는 쪽에 따라 시작 핀이
    // 바뀐다).
    Optional<Guid> connectReroute_;
    Vec2 connectOrigin_{};
    // 핀 흐림 판정의 번호와 흐림을 정한 노드다(11.4.16절 GD-V140 — 화면에 들어온 노드만 정한다).
    uint32 connectDimEpoch_ = 0;
    Array<Guid> connectDimmed_;
    // 옮기기가 끊어 한쪽 끝을 잃은 노드다. 놓을 때 끝이 채워지지 않으면 되돌린다(NodeGraph 10.2절).
    Array<Guid> connectMoveNodes_;
    // 이 drag에서 판정·모델 읽기 실패 Warning을 이미 남겼다.
    bool connectCheckWarned_ = false;
    // 이 drag에서 피드백 상자 만들기 실패 Warning을 이미 남겼다.
    bool connectFeedbackWarned_ = false;
    ConnectionDropHandler onConnectionDrop_;
    GraphDropHandler dropHandler_;
    MenuTypeFilter menuTypeFilter_;
    MenuEntrySource menuEntrySource_;
    NodeKeySource nodeKeySource_;
    // 마지막에 누른 채인 키 조합과 그 사용자다(nodeKeySource_가 있을 때만 적는다).
    Optional<ui::KeyChord> heldChord_;
    uint32 heldKeyUser_ = 0;
    // 마지막에 연 노드 메뉴의 호스트 처리다(캔버스의 메뉴면 비었다).
    GraphNodeTypeMenu hostMenu_;
    GraphAssetFieldFactory assetFieldFactory_;
    PreparePasteHandler onPreparePaste_;
    ConfirmDeleteHandler onConfirmDelete_;
    // 지우라는 답을 받고 지우는 중이다.
    bool deleteConfirmed_ = false;
    // 노드 생성 메뉴(NG5e1)다: 문맥 메뉴 자리 anchor(원점에 크기 0), 연 그래프 점, 끈 핀, 열기
    // 직전에 모아 factory가 복사해 가는 항목.
    SharedPtr<ui::MenuAnchor> actionAnchor_;
    Vec2 menuGraphPoint_{};
    uint32 menuUser_ = 0;
    Array<GraphPinRef> menuPins_;
    Array<nodegraph::GraphActionEntry> menuEntries_;
    // 노드·핀 문맥 메뉴(NG5e2b)다: 자리 anchor, 연 대상·자리·사용자, 핀 메뉴의 간선과 하위 메뉴
    // 이름 (열 때 짓는다 — 메뉴가 열린 동안 하위 메뉴 채우기·항목 실행이 쓴다), 확장 문맥의 선택
    // 사본.
    SharedPtr<ui::MenuAnchor> contextAnchor_;
    GraphContextMenuKind contextKind_ = GraphContextMenuKind::Empty;
    // 노드의 단추가 연 메뉴면 그 단추다.
    Optional<GraphNodeButton> contextButton_;
    // 안쪽 핀이 연 메뉴면 그 핀이다.
    Optional<GraphInnerPinRef> contextInnerPin_;
    Guid contextNode_;
    Guid contextComment_;
    GraphPinRef contextPin_;
    Vec2 contextPoint_{};
    uint32 contextUser_ = 0;
    Array<nodegraph::GraphEdge> contextLinks_;
    Array<Guid> contextLinkNodes_;
    Array<Text> contextBreakLabels_;
    Array<Text> contextJumpLabels_;
    Array<Text> contextStraightenLabels_;
    // 마지막 메뉴 만들기가 남는 항목 없음으로 끝났는지다(열기의 NotFound 원인 구분).
    bool contextEmpty_ = false;
    // 호스트 팝업이다: 자리 anchor, 여는 동안만 쥐는 내용, 닫힘 알림.
    SharedPtr<ui::MenuAnchor> popupAnchor_;
    SharedPtr<ui::Element> popupContent_;
    // OpenMenu가 채울 메뉴다(여는 동안만 있다).
    FillMenuHandler popupFill_;
    Delegate<void()> popupClosed_;
    Array<Guid> selectionScratch_;
    // 핀 값(NG5e2)이다: 글 칸 clipboard, 읽기 실패를 남긴 핀, 값을 쓰는 것(색 bracket은
    // SetModel 뒤에도 연 모델에 닫는다).
    ui::Platform platform_{};
    // 값을 읽지 못해 Warning을 남긴 핀이다(노드마다 핀 목록 — 같은 핀은 한 번).
    HashMap<Guid, Array<Name>> loggedPinValues_;
    GraphPinValueWriter pinValues_;
    // 편집 명령(NG5f1)이다: 범위 명령 목록, 복사·붙여넣기 문맥, 붙이는 자리(그래프 좌표 — 비면
    // 패널 가운데), Paste 켜짐 질의가 마지막으로 남긴 클립보드 읽기 오류(같은 오류는 한 번만).
    SharedPtr<ui::CommandList> commands_;
    SharedPtr<ui::CommandList> graphEditorCommands_;
    GraphCanvasClipboard clipboard_;
    Optional<Vec2> pastePoint_;
    mutable Optional<ErrorCode> pasteProbeError_;
};

} // namespace rocks::editor
