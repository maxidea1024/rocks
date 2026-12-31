#pragma once

#include <Base/Guid.h>
#include <Core/Containers/Array.h>
#include <Core/Delegate.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <GraphView/GraphHistory.h>
#include <GraphView/GraphSwitch.h>
#include <GraphView/GraphViewModelListener.h>

namespace rocks::ui {

class MenuBuilder;

} // namespace rocks::ui

namespace rocks::editor {

class GraphCanvas;
class GraphViewModel;

// 경로와 지나온 길 목록의 한 줄이다.
struct GraphPlace {
    explicit GraphPlace(Allocator& allocator) noexcept : name(allocator) {
    }

    Guid graph;
    // 그래프의 이름이다(ReadGraphDisplayName). 주 그래프면 비었고, 보이는 쪽이 문서의 이름을 쓴다.
    String name;
    // 지나온 길의 자리다(CollectHistory). 경로에서는 뜻이 없다.
    usize entry = 0;
};

// 하위 그래프가 있는 문서에서 그래프 사이를 옮긴다(Docs/Design/NodeGraph 11.4.20절 GD-V155 — UE
// FDocumentTracker와 FBlueprintEditor의 Navigate 함수들). 창이 하나를 갖고 캔버스를 준다. 캔버스가
// 그래프를 바꾸면 무엇이 바꿨든 지나온 길에 적으므로, 찾기 결과나 진단을 눌러 간 뒤에도 뒤로 올 수
// 있다. 캔버스의 이동 키와 마우스 엄지 단추, 빈 곳 두 번 누르기도 받는다.
//
// 사용 예(창 짓기):
//   GraphNavigator navigator(allocator);
//   if (auto started = navigator.Start(canvas); !started) { return started; }
//   canvas->SetOnNodeDoubleClicked(GraphCanvas::NodeDoubleClickedHandler::CreateLambda(
//       [&navigator](Guid node) noexcept { (void)navigator.Enter(node); }));
//   ...
//   navigator.Stop();   // 창을 내리기 전
//
// 수명: 캔버스는 약하게, 그 모델은 세게 쥔다. 캔버스의 SetOnGraphSwitched, SetOnNavigate,
// SetOnPresentationChanged를 쓰므로 Start와 Stop 사이에 다른 쪽이 그것을 바꾸지 않는다. 스레드: UI
// 스레드 전용이다.
class ROCKS_GRAPHVIEW_API GraphNavigator final : private GraphViewModelListener {
public:
    explicit GraphNavigator(Allocator& allocator) noexcept;
    ~GraphNavigator() noexcept;

    GraphNavigator(const GraphNavigator&) = delete;
    GraphNavigator& operator=(const GraphNavigator&) = delete;

    // 그래프를 새 탭으로 여는 함수다. 열었으면 참이다.
    using OpenInNewTabHandler = Delegate<bool(Guid graph)>;

    // canvas를 따른다. 지금 보이는 그래프가 첫 자리다. 모델은 나중에 넣어도 된다. 오류: 빈 canvas
    // InvalidArgument, 이미 시작함 AlreadyExists, 할당·구독 실패(시작하지 않은 상태다).
    Result<void> Start(const SharedPtr<GraphCanvas>& canvas) noexcept;
    // 캔버스에서 떨어지고 지나온 길을 비운다. 여러 번 불러도 된다.
    void Stop() noexcept;

    bool IsStarted() const noexcept {
        return isStarted_;
    }

    // 지나온 길의 이웃 자리로 가고 그때의 보기를 되돌린다. 갈 곳이 없으면 거짓이다.
    bool GoBack() noexcept;
    bool GoForward() noexcept;
    // 지나온 길의 entry번째 자리로 간다(CollectHistory가 준 번호). 범위 밖이거나 그 그래프가 문서에
    // 없으면 거짓이다.
    bool GoTo(usize entry) noexcept;
    bool CanGoBack() const noexcept;
    bool CanGoForward() const noexcept;

    // 지금 그래프의 주인 노드가 있는 그래프로 간다. 주 그래프면 거짓이다.
    bool GoToParent() noexcept;
    bool CanGoToParent() const noexcept;
    // 지금 그래프의 노드 가운데 하위 그래프를 가진 것이 있는지다.
    bool HasChildren() const noexcept;
    // 지금 그래프의 노드가 가진 하위 그래프의 목록을 포인터 자리에 연다. 하나여도 연다(UE
    // NavigateToChildGraph — 갈 곳을 보고 고른다). 없으면 거짓이다.
    bool OpenChildMenu() noexcept;
    // node의 하위 그래프로 간다. 여럿이면 종류가 적은 첫 역할이다. 하위 그래프가 없으면 거짓이다.
    // 노드를 두 번 누를 때 부른다. Shift를 누르고 있으면 새 탭으로 연다(OpenByInput).
    bool Enter(Guid node) noexcept;
    // graph로 간다. 문서에 없으면 거짓이다(Warning).
    bool Open(Guid graph) noexcept;
    // 사용자가 고른 graph로 간다. Shift를 누르고 있고 SetOnOpenInNewTab이 있으면 새 탭으로 열고,
    // 아니면 Open이다. 하위 그래프 목록과 경로의 조각과 Enter가 부른다.
    bool OpenByInput(Guid graph) noexcept;
    // 새 탭으로 여는 처리기다(11.4.23절 GD-V177). 없으면 Shift를 보지 않는다. GraphTabs가 쓴다.
    void SetOnOpenInNewTab(OpenInNewTabHandler&& handler) noexcept;

    // 주 그래프부터 지금 그래프까지의 경로를 out에 담는다(먼저 비운다). 보이는 그래프가 없으면
    // 비었다(닫힌 모델도 그렇다). 오류: 할당 실패, 문서 읽기 오류, 보던 그래프가 문서에서
    // 사라졌고 캔버스가 아직 옮기지 않았으면 NotReady(다음 배치 뒤에 Revision이 다시 커진다).
    Result<void> CollectTrail(Array<GraphPlace>& out) const noexcept;
    // direction 쪽의 지나온 자리를 가까운 것부터 담는다(먼저 비운다). 오류는 CollectTrail과 같다.
    Result<void> CollectHistory(GraphHistoryDirection direction,
                                Array<GraphPlace>& out) const noexcept;

    // 경로, 이름, 갈 수 있는지가 바뀌었을 때마다 커진다. 보이는 쪽이 프레임마다 견준다.
    uint64 Revision() const noexcept {
        return revision_;
    }

    const GraphHistory& History() const noexcept {
        return history_;
    }

    // 따르는 캔버스다(없거나 사라졌으면 빈 포인터).
    SharedPtr<GraphCanvas> Canvas() const noexcept;

private:
    void OnModelChanged(const nodegraph::GraphChangeBatch& batch, bool own) noexcept override;
    void OnModelClosed() noexcept override;

    void OnGraphSwitched(const GraphSwitch& change) noexcept;
    bool OnNavigate(GraphNavigation where) noexcept;
    bool CanNavigate(GraphNavigation where) const noexcept;
    // 읽을 수 있는 모델이 있는지다.
    bool HasModel() const noexcept;
    // 지금 그래프의 부모다. 없으면 0이다.
    Guid Parent() const noexcept;
    // 캔버스의 지금 모델을 구독한다(앞의 것은 뗀다).
    Result<void> Follow(const SharedPtr<GraphViewModel>& model) noexcept;
    bool Go(GraphHistoryDirection direction) noexcept;
    bool CanGo(GraphHistoryDirection direction) const noexcept;
    Result<void> FillChildMenu(ui::MenuBuilder& menu) noexcept;
    // 지금 그래프의 노드가 가진 하위 그래프를 이름순으로 담는다.
    Result<void> CollectChildren(Array<GraphPlace>& out) const noexcept;

    Allocator& allocator_;
    GraphHistory history_;
    WeakPtr<GraphCanvas> canvas_;
    SharedPtr<GraphViewModel> model_;
    OpenInNewTabHandler onOpenInNewTab_;
    // 지나온 길을 따라가는 중이면 그 자리다. 캔버스의 알림이 새 항목을 만들지 않는다.
    Optional<usize> moving_;
    uint64 revision_ = 1;
    bool isStarted_ = false;
    // 모델이 닫혔다. 닫힌 모델은 다시 읽을 수 없다.
    bool isModelClosed_ = false;
    // 하위 그래프 목록이 열려 있다. 목록의 항목이 이 객체를 가리킨다.
    bool isMenuOpen_ = false;
};

} // namespace rocks::editor
