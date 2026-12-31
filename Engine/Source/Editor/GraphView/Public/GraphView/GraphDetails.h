#pragma once

#include <Base/Guid.h>
#include <Core/Delegate.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <EditorBackend/GraphEditing/GraphNodeEditing.h>
#include <Localization/Text.h>
#include <Object/ObjectHandle.h>

namespace rocks::nodegraph {

struct GraphNode;

} // namespace rocks::nodegraph

namespace rocks::ui {

class DockManager;
class UiTimer;

} // namespace rocks::ui

namespace rocks::editor {

class AssetEditorWindow;
class GraphCanvas;
struct AssetDetailsContent;

// 그래프에서 아무것도 고르지 않았을 때 대신 보일 노드다(node가 0이면 에셋을 보인다).
struct GraphDetailsNode {
    Guid graph;
    Guid node;
};

// GraphDetails의 재료다. 가리키는 것은 Stop까지 산다.
struct GraphDetailsArgs {
    // 거짓이면 노드가 아니라 에셋을 보인다(예: 머티리얼의 결과 노드).
    using ShowsNodeCheck = Delegate<bool(const nodegraph::GraphNode& node)>;
    using FallbackNode = Delegate<GraphDetailsNode()>;
    // 거절 알림의 까닭이다. 빈 글이면 명령 결과의 이름을 쓴다.
    using RejectReason = Delegate<Text(const CommandResult& result)>;
    using RejectedHandler = Delegate<void(const CommandResult& result)>;

    GraphEditing* graphs = nullptr;
    GraphCommands* commands = nullptr;
    // 그래프 세션이 열린 문서와 객체다.
    DocumentId document{};
    ObjectHandle object{};
    SharedPtr<GraphCanvas> canvas{};
    SharedPtr<ui::DockManager> docks{};
    // 세부 내용이 든 docks의 탭이다.
    StringView tab{};
    // 세부 공장이 만든 내용이다. retarget이 있어야 한다.
    AssetDetailsContent* content = nullptr;
    // 거절 알림을 띄울 창이다(없으면 로그만 남는다).
    AssetEditorWindow* window = nullptr;
    // 비면 모든 노드를 보인다.
    ShowsNodeCheck showsNode{};
    // 그래프 밖에서 고른 것이 뜻하는 노드다(비면 없음). 그 노드는 설명 없이 속성만 보인다.
    FallbackNode fallback{};
    GraphNodeEditing::PropertyChangeHandler propertyChange{};
    RejectReason rejectReason{};
    // 거절을 창이 스스로 알릴 때 쓴다(있으면 window와 rejectReason을 쓰지 않는다).
    RejectedHandler rejected{};
};

// 그래프 편집기 창의 Details 탭이 고른 노드를 따라가게 한다(Docs/Design/NodeGraph 11.4.13절 — UE
// FMaterialEditor와 FMetasoundEditor의 SetSelection). 머티리얼 창과 사운드 그래프 창이 함께 쓴다.
//   - 노드를 고르면 노드, 주석만 고르면 주석, 고른 것이 없으면 fallback의 노드나 에셋을 보인다.
//   - 선택 통지는 배치 안에서 오므로 다음 프레임에 바꾼다.
//   - 고른 노드의 종류가 바뀌면 행을 다시 짓는다.
//   - 문서가 거절한 편집은 창 알림으로 보인다.
//
// 사용 예(그래프 창):
//   details_ = UniquePtr<GraphDetails>::TryMake(allocator_, allocator_) ...;
//   if (auto started = details_->Start({.graphs = editor.graphs, ...}); !started) { ... }
//   canvas_->SetOnSelectionChanged(GraphCanvas::SelectionChangedHandler::CreateLambda(
//       [this]() noexcept { details_->OnSelectionChanged(); }));
//   ... 닫을 때: details_->Stop(), 캔버스 처리기 떼기, 세부 내용의 release, details_ 부수기
//
// 수명: 세부 내용이 대리 문서에서 손을 뗀(release) 뒤 부순다. UI 스레드 전용이다.
class ROCKS_GRAPHVIEW_API GraphDetails final {
public:
    explicit GraphDetails(Allocator& allocator) noexcept;
    ~GraphDetails() noexcept;

    GraphDetails(const GraphDetails&) = delete;
    GraphDetails& operator=(const GraphDetails&) = delete;

    // 한 번만 부른다. 오류: 재료가 모자라거나 내용이 대상을 바꾸지 못함 InvalidArgument, 두 번째
    // 호출 AlreadyExists, GraphNodeEditing::Start의 오류. 실패하면 부수기만 한다.
    Result<void> Start(GraphDetailsArgs&& args) noexcept;

    // 예약과 통지를 끊는다. 그 뒤에는 세부 내용을 건드리지 않는다. Nodes는 부술 때까지 남는다.
    void Stop() noexcept;

    // 따라갈 캔버스를 바꾸고 그 선택을 보인다. 탭이 여럿인 창이 활성 캔버스가 바뀔 때 부른다.
    // 모델은 같아야 한다.
    void SetCanvas(const SharedPtr<GraphCanvas>& canvas) noexcept;

    // 그래프 선택이나 fallback이 고르는 노드가 바뀌었다. 다음 프레임에 따라간다.
    void OnSelectionChanged() noexcept;

    // 그래프에서 고르지 않은 노드를 보인다(예: 파라미터 목록에서 고른 노드). 그래프 선택이
    // 바뀌거나 그 노드가 사라지면 선택으로 돌아간다. 다음 프레임에 바꾼다. 부른 탭이 같은 묶음에
    // 있을 수 있으므로 Details 탭은 앞으로 가져오지 않고 깜빡이기만 한다.
    void ShowNode(const GraphNodePlace& place) noexcept;

    // ShowNode로 보인 노드가 문서에 남아 있는지 본다. 사라졌으면 다음 프레임에 선택으로 돌아간다.
    // 문서가 바뀔 때마다 부른다. 문서를 다른 쪽이 잡아 읽지 못했으면 거짓이다.
    bool DropMissingNode() noexcept;

    // 미룬 일을 지금 한다(프레임이 없는 시험과 self-test).
    void Flush() noexcept;

    // Details가 노드나 주석을 보이는지다(거짓이면 에셋).
    bool ShowsNodes() const noexcept {
        return showingNodes_;
    }

    // 대리 편집이다(Start 성공 뒤 — 그 전에는 null).
    GraphNodeEditing* Nodes() const noexcept {
        return nodes_.Get();
    }

private:
    void Schedule() noexcept;
    // 지금 선택을 보인다. 오류: 대리 값을 끄는 중이거나 문서를 다른 쪽이 잡음 Busy, 그 밖은 읽기와
    // 대상 바꾸기의 오류.
    Result<void> ShowSelection() noexcept;
    Result<void> ShowAsset() noexcept;
    // ShowNode의 노드를 보인다. 그 노드가 사라졌으면 거짓이다. 오류는 ShowSelection과 같다.
    Result<bool> ShowPlacedNode() noexcept;
    // 대리 객체를 세부 내용의 대상으로 준다.
    Result<void> ShowTargets() noexcept;
    // 종류가 바뀐 노드의 행을 다시 짓는다.
    void ShowRetyped() noexcept;
    // 탭이 뒤에 있으면 앞으로 가져와 깜빡인다.
    void Reveal() noexcept;
    void NotifyRejected(const CommandResult& result) noexcept;

    Allocator& allocator_;
    GraphDetailsArgs args_{};
    String tab_;
    UniquePtr<GraphNodeEditing> nodes_;
    SharedPtr<ui::UiTimer> timer_;
    // ShowNode로 받은 노드다(없으면 선택을 따라간다).
    Optional<GraphNodePlace> placed_;
    // 세부 내용이 행을 지은 때의 GraphNodeEditing::TypeRevision이다.
    uint32 shownTypes_ = 0;
    bool selectionPending_ = false;
    bool showingNodes_ = false;
    bool running_ = false;
};

} // namespace rocks::editor
