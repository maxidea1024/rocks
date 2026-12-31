#pragma once

#include <Base/Guid.h>
#include <Core/Containers/Array.h>
#include <Core/Delegate.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>
#include <GraphView/GraphActiveCanvas.h>
#include <GraphView/GraphTab.h>
#include <GraphView/GraphViewModelListener.h>
#include <Localization/Text.h>
#include <UiCore/VectorImageKey.h>

namespace rocks::ui {

class BindingManager;
class CommandList;
class CommandSet;
class DockManager;
class TextShaper;

} // namespace rocks::ui

namespace rocks::editor {

class GraphCanvas;
class GraphViewModel;

// GraphTabs의 재료다. 포인터가 가리키는 것은 Stop까지 산다.
struct GraphTabsArgs {
    SharedPtr<ui::TextShaper> shaper{};
    SharedPtr<GraphViewModel> model{};
    // 첫 탭의 도킹 id다. 새 탭은 이 id에 번호를 붙인다.
    StringView firstTab{};
    // 첫 탭을 창 메뉴에서 다시 열 때의 이름이다. 문서의 이름이 없을 때 탭에도 보인다.
    Text title{};
    ui::VectorImageKey icon{};
    // ElementCommands를 만들 명령 셋과 단축키다(캔버스의 SetCommands에 주는 것과 같다). 없으면 그
    // 목록이 없다.
    const ui::CommandSet* graphEditor = nullptr;
    const ui::BindingManager* bindings = nullptr;
    // 만든 탭의 캔버스에 창의 것을 단다(모양, 핀 처리기, 클립보드, 명령, 처리기, 지금의 진단).
    // 모델은 이미 들어 있다. 실패하면 그 탭을 만들지 않는다.
    Delegate<Result<void>(GraphTab&)> equip{};
    // equip이 단 것을 뗀다. 캔버스는 이보다 오래 살 수 있다. equip이 실패한 탭에도 부른다.
    Delegate<void(GraphTab&)> strip{};
    // 활성 캔버스가 바뀌었다. 초점 통지 안에서도 부르므로 화면 나무와 초점을 바꾸지 않는다.
    Delegate<void()> activeChanged{};
    // 활성 캔버스의 선택이 바뀌었다(GraphCanvas::SetOnSelectionChanged와 같은 때).
    Delegate<void()> selectionChanged{};
};

// 그래프 편집기 창의 그래프 탭들이다(Docs/Design/NodeGraph 11.4.23절 GD-V177 — UE
// FDocumentTracker). 탭마다 캔버스와 지나온 길이 따로 있고, 첫 탭은 늘 있다. Shift를 누른 채 노드를
// 두 번 누르거나 하위 그래프 목록과 경로에서 고르면 새 탭으로 연다. 창의 나머지(Details, Members,
// 명령)는 활성 캔버스를 따른다. 활성 캔버스는 마지막에 초점이 있던 캔버스다. 그것이 가려지면 새로
// 앞에 나온 캔버스가 활성이다. 보던 그래프가 문서에서 사라진 탭은 닫고, 첫 탭은 남은 부모로 옮긴다.
//
// 사용 예(창):
//   GraphTabs tabs(allocator);
//   if (auto started = tabs.Start({.shaper = shaper, .model = model, .firstTab = GraphTabId, .title
//   = name,
//                                  .equip = ..., .strip = ..., .activeChanged = ...}); !started) {
//                                  ... }
//   if (auto added = tabs.Register(docks); !added) { ... }   // 첫 탭을 등록한다. 여는 것은 창이
//   한다
//   ...
//   tabs.Update();                        // 프레임마다
//   GraphCanvas& canvas = tabs.ActiveCanvas();
//   ...
//   tabs.Stop();                          // 모델을 놓기 전
//
// 수명: 등록한 탭의 내용은 도킹 영역이 쥐어 이 객체보다 오래 산다. Stop이 캔버스에서 모델과
// 처리기를 뗀다. Stop 뒤에도 탭과 캔버스는 이 객체가 사라질 때까지 남는다. UI 스레드 전용이다.
class ROCKS_GRAPHVIEW_API GraphTabs final : private GraphViewModelListener {
public:
    explicit GraphTabs(Allocator& allocator) noexcept;
    ~GraphTabs() noexcept;

    GraphTabs(const GraphTabs&) = delete;
    GraphTabs& operator=(const GraphTabs&) = delete;

    // 모델을 구독하고 첫 탭을 만든다. 한 번만 부른다. 오류: 빠진 재료 InvalidArgument, 두 번째 호출
    // AlreadyExists, equip과 캔버스와 이동 줄의 오류.
    Result<void> Start(GraphTabsArgs&& args) noexcept;
    // 첫 탭을 docks에 등록하고, 새 탭을 그 묶음에 열게 한다. 첫 탭은 닫을 수 없다. 오류: Start 전
    // NotReady, 두 번째 호출 AlreadyExists, 도킹 등록의 오류.
    Result<void> Register(const SharedPtr<ui::DockManager>& docks) noexcept;
    // 모델을 떼고 모든 캔버스를 비운다. 여러 번 불러도 된다.
    void Stop() noexcept;

    // 닫힌 탭과 그래프가 사라진 탭을 없애고, 활성 탭과 탭 이름과 이동 줄을 맞춘다. 캔버스를
    // 배치하기 전에 프레임마다 부른다.
    void Update() noexcept;
    // 다음 프레임에 할 일이 남았는지다.
    bool NeedsUpdate() const noexcept;

    // graph를 새 탭으로 연다. 그 그래프를 보이는 탭이 있으면 그 탭으로 간다. 어느 쪽이든 활성이
    // 되고 초점을 받는다. 문서에 없는 그래프거나 탭을 만들지 못하면 거짓이다(로그를 남긴다).
    bool OpenInNewTab(Guid graph) noexcept;
    // graph를 보일 캔버스를 고르고 그 탭을 앞에 낸다: 이미 보이는 탭, 없으면 활성 탭이다. 그래프를
    // 바꾸지는 않는다. 찾기 결과와 진단에서 갈 때 쓴다.
    //
    // 사용 예:
    //   (void)tabs.Reveal(graph)->ShowNodes(graph, nodes);
    SharedPtr<GraphCanvas> Reveal(Guid graph) noexcept;
    // Reveal한 탭에서 graph를 연다. inNewTab이면 OpenInNewTab이다. 목록에서 그래프를 두 번 누를 때
    // 부른다. 목록이 떠 있는 창에 있을 수 있어 Shift는 목록이 자기 창의 Application에서 읽어 준다.
    // 열지 못하면 거짓이다.
    bool Open(Guid graph, bool inNewTab) noexcept;
    // tab을 활성으로 한다. 초점과 탭의 앞뒤는 바꾸지 않는다.
    void Activate(GraphTab& tab) noexcept;

    // 주 그래프를 보이는 탭과 이동 줄의 첫 조각에 보일 이름이다.
    void SetDocumentName(const Text& name) noexcept;

    // Start가 성공한 뒤부터 있다.
    bool HasTabs() const noexcept {
        return active_ != nullptr;
    }

    // 아래의 셋은 HasTabs일 때만 부른다.
    GraphTab& ActiveTab() const noexcept {
        return *active_;
    }

    GraphCanvas& ActiveCanvas() const noexcept {
        return *active_->canvas_;
    }

    GraphTab& FirstTab() const noexcept {
        return *tabs_[0];
    }

    usize Count() const noexcept {
        return tabs_.Size();
    }

    // 만든 차례의 index번째 탭이다(0이 첫 탭).
    GraphTab& At(usize index) const noexcept {
        return *tabs_[index];
    }

    // tab이 자기 묶음의 앞에 있어 캔버스가 화면에 보이는지다. Register 전이면 거짓이다.
    bool IsShown(const GraphTab& tab) const noexcept;

    // 활성 캔버스가 적힌 자리다. 명령 목록처럼 오래 사는 것이 함께 쥔다.
    const SharedPtr<GraphActiveCanvas>& Active() const noexcept {
        return shared_;
    }

    // 활성 캔버스의 GraphEditor 명령 목록으로 넘기는 목록이다(AssetEditorContent::elementCommands).
    // 툴바는 창을 열 때 목록을 한 번만 받으므로 캔버스의 것을 바로 주지 않는다. 명령 셋을 주지
    // 않았으면 비었다.
    const SharedPtr<ui::CommandList>& ElementCommands() const noexcept {
        return elementCommands_;
    }

private:
    void OnModelChanged(const nodegraph::GraphChangeBatch& batch, bool own) noexcept override;
    void OnModelClosed() noexcept override;

    // graph(비었으면 주 그래프)를 보이는 탭을 만들어 목록 끝에 더한다.
    Result<GraphTab*> MakeTab(StringView dockId, Guid graph) noexcept;
    Result<void> Fill(GraphTab& tab, Guid graph) noexcept;
    Result<void> MakeContent(GraphTab& tab) noexcept;
    Result<void> MakeElementCommands() noexcept;
    // 탭 하나를 도킹 영역에 등록한다. 여는 일은 하지 않는다.
    Result<void> AddToDocks(GraphTab& tab, ui::DockManager& area, bool isFirst) noexcept;
    // 새 탭을 활성 탭의 묶음에 연다.
    Result<void> DockBeside(GraphTab& tab) noexcept;
    // 캔버스와 이동에서 처리기와 모델을 뗀다.
    void TearDown(GraphTab& tab) noexcept;
    // 탭을 목록과 도킹 영역에서 없앤다. 활성이었으면 그 앞의 활성이 받는다.
    void Remove(usize index) noexcept;
    GraphTab* FindShowing(Guid graph) const noexcept;
    // 가장 나중에 활성이던 탭이다. except는 뺀다.
    GraphTab* LatestExcept(const GraphTab* except) const noexcept;
    void RemoveClosed() noexcept;
    void RemoveLost() noexcept;
    // 활성 캔버스가 가려졌으면 새로 앞에 나온 캔버스를 활성으로 한다.
    void FollowShown() noexcept;
    void NoteShown() noexcept;
    void OnFocusEntered(GraphTab& tab) noexcept;
    // 탭을 앞에 낸다.
    void BringForward(GraphTab& tab) noexcept;
    // 활성 캔버스에 초점을 준다. 아직 화면에 없으면 다음 갱신에서 한 번 더 해 본다.
    void FocusActive() noexcept;
    void TryFocusActive() noexcept;
    void RefreshTitles() noexcept;
    Result<void> RefreshTitle(GraphTab& tab) noexcept;

    Allocator& allocator_;
    GraphTabsArgs args_{};
    String firstTab_;
    Text documentName_;
    // 첫 탭이 0번이다. GraphTab의 주소를 처리기가 쥔다.
    Array<UniquePtr<GraphTab>> tabs_;
    GraphTab* active_ = nullptr;
    SharedPtr<GraphActiveCanvas> shared_;
    SharedPtr<ui::DockManager> docks_;
    SharedPtr<ui::CommandList> elementCommands_;
    uint64 activations_ = 0;
    // 새 탭의 id에 붙일 번호다. 다시 쓰지 않는다.
    uint32 nextNumber_ = 1;
    bool isStarted_ = false;
    bool isModelClosed_ = false;
    bool focusPending_ = false;
    // 문서가 바뀌어 사라진 그래프가 있을 수 있다.
    bool lostPending_ = false;
};

} // namespace rocks::editor
