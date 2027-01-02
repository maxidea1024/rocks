#pragma once

#include "../Export/PlantExportView.h"
#include "../Parameters/PlantParameterEditing.h"
#include "../Graph/PlantGraphMessages.h"
#include "../Preview/PlantPreview.h"
#include "../Session/PlantGraphSession.h"

#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <EditorFramework/Shell/AssetDetailsExtension.h>
#include <GraphView/GraphDetails.h>
#include <GraphView/GraphViewModelListener.h>
#include <NodeGraphTools/GraphActions.h>
#include <Object/AssetId.h>
#include <Object/ObjectHandle.h>
#include <PlantGraphExport/PlantPackageMeshes.h>
#include <PlantGraphExport/PlantPackageSurfaces.h>

namespace rocks {

class WorkerScheduler;

} // namespace rocks

namespace rocks::nodegraph {

struct GraphDocument;
struct GraphTextContext;

} // namespace rocks::nodegraph

namespace rocks::ui {

class CommandList;
class CommandSet;
class DockManager;
class MenuBuilder;

} // namespace rocks::ui

namespace rocks::editor {

class EditDocument;
class EditorAssetSession;
class EditorNotifications;
class EditorViewportModuleApi;
class GraphCanvas;
class GraphFindResults;
class GraphPalette;
class GraphSessionModel;
class GraphViewRead;
class GraphVisualRegistry;
class MessageLogListView;
class PreviewSceneTab;
class ShellExtensions;
struct AssetEditorArgs;
struct GraphContextMenuContext;
struct PanelSelfCheckContext;

} // namespace rocks::editor

namespace rocks::plant {

class PlantGraphNodeRegistry;
class PlantParameterNodeLayout;
class PlantParametersLayout;
class PlantResolvedDocument;
class PlantTableView;

// 창 하나를 지을 재료다. 포인터가 가리키는 것은 창 내용의 Release까지 산다.
struct PlantGraphWindowArgs {
    const editor::AssetEditorArgs* editor = nullptr;
    // 세부 정보의 내용을 만드는 곳이다.
    editor::ShellExtensions* extensions = nullptr;
    SharedPtr<ui::CommandSet> commandSet;
    PlantGraphNodeRegistry* nodes = nullptr;
    SharedPtr<const editor::GraphVisualRegistry> visuals;
    // 식물 계산을 나눌 worker다. null이면 한 스레드로 계산한다.
    WorkerScheduler* scheduler = nullptr;
    // 캔버스의 편집 명령 셋이다(셸의 Generic·GraphEditor).
    const ui::CommandSet* generic = nullptr;
    const ui::CommandSet* graphEditor = nullptr;
    // 없으면 Preview Scene Settings 탭이 없다.
    editor::EditorViewportModuleApi* viewports = nullptr;
    // 내보낸 결과를 알리는 곳이다. 없으면 알리지 않는다.
    editor::EditorNotifications* notifications = nullptr;
};

// 식물 그래프 편집기의 창 내용이다(Docs/Design/Foliage 21.3절): 왼쪽 미리보기, 오른쪽 위 그래프,
// 오른쪽 아래 세부 정보다. 고른 노드까지 계산한 식물을 보인다.
//
// 사용 예(편집기 공장):
//   auto window = SharedPtr<PlantGraphWindow>::TryMake(allocator, allocator);
//   if (auto built = window.Value()->Build(args); !built) { ... }
//   content.element = SharedPtr<ui::Element>(window.Value()->Docks());
//   content.release = ...;   // window->Release()
//
// 수명: host가 쥔 release가 이 객체를 쥔다. 캔버스와 명령 목록은 host 메뉴 문맥 때문에 더 오래 살
// 수 있다. Release 뒤의 캔버스에는 모델이 없고 명령은 꺼진다. UI 스레드 전용이다.
class PlantGraphWindow final : private editor::GraphViewModelListener {
public:
    explicit PlantGraphWindow(Allocator& allocator) noexcept;
    ~PlantGraphWindow() noexcept;

    PlantGraphWindow(const PlantGraphWindow&) = delete;
    PlantGraphWindow& operator=(const PlantGraphWindow&) = delete;

    // 오류: 재료가 모자람 InvalidArgument, 셸의 그래프 편집 기반이나 캔버스 명령 셋이 없음
    // NotReady, 그래프 세션·캔버스·독 영역의 오류. 실패하면 지은 것을 놓는다.
    Result<void> Build(const PlantGraphWindowArgs& args) noexcept;

    // 도는 계산이 끝나기를 기다리고 그래프와 미리보기를 놓는다. 두 번 불러도 된다.
    void Release() noexcept;

    // 밀린 계산과 화면을 갱신한다(셸 프레임마다).
    void Update() noexcept;
    bool NeedsFrames() const noexcept;

    const SharedPtr<ui::DockManager>& Docks() const noexcept {
        return docks_;
    }

    const SharedPtr<ui::CommandList>& Commands() const noexcept {
        return commands_;
    }

    // 캔버스의 GraphEditor 명령 목록이다(툴바 Auto Arrange).
    SharedPtr<ui::CommandList> ElementCommands() const noexcept;

    editor::GraphCanvas* Canvas() const noexcept {
        return canvas_.Get();
    }

    const PlantGraphSession* Session() const noexcept {
        return session_.Get();
    }

    const PlantPreview& Preview() const noexcept {
        return preview_;
    }

    // 색의 양 끝을 정한다. least가 most보다 크지 않아야 한다.
    void SetValueRange(const PlantValueRange& range) noexcept;

    const SharedPtr<ui::TextShaper>& Shaper() const noexcept {
        return shaper_;
    }

    PlantTableView* DataTable() const noexcept {
        return table_.Get();
    }

    const PlantGraphMessages* Messages() const noexcept {
        return messages_.Get();
    }

    const PlantExportView& Exporting() const noexcept {
        return exporting_;
    }

    bool ShowsNodeDetails() const noexcept {
        return nodeDetails_.ShowsNodes();
    }

    // 지금 보는 노드다. 볼 것이 없으면 0이다.
    Guid ViewedNode() const noexcept {
        return viewed_;
    }

    // 다른 노드를 골라도 보는 노드가 그대로인지다.
    bool IsLocked() const noexcept {
        return isLocked_;
    }

    // 셸 self-test의 내용 검사다. 실패는 Error 로그와 거짓이다. 문서는 바꾸지 않는다.
    bool SelfCheck(const editor::PanelSelfCheckContext& context) noexcept;

private:
    // --- GraphViewModelListener ---
    void OnModelChanged(const nodegraph::GraphChangeBatch& batch, bool own) noexcept override;

    Result<void> BuildGraph(const PlantGraphWindowArgs& args) noexcept;
    Result<void> BuildSession(const PlantGraphWindowArgs& args) noexcept;
    Result<void> BuildPalette(const PlantGraphWindowArgs& args) noexcept;
    Result<void> BuildLists(const PlantGraphWindowArgs& args) noexcept;
    // 세부 정보와 Parameters 탭의 내용을 만든다.
    Result<void> BuildDetails(const PlantGraphWindowArgs& args) noexcept;
    Result<void> BuildDocks(const PlantGraphWindowArgs& args) noexcept;
    Result<void> BuildPreviewScene(const PlantGraphWindowArgs& args,
                                   ui::DockManager& area) noexcept;
    Result<void> FollowSelection(const PlantGraphWindowArgs& args) noexcept;
    Result<void> BuildCommands(const PlantGraphWindowArgs& args) noexcept;

    Result<void> MakePlan(PlantGraphPlan& plan, Array<PlantGraphProblem>& problems) noexcept;
    // document에 에셋의 밖으로 낸 값을 넣는다.
    Result<void> Resolve(const nodegraph::GraphDocument& document, PlantResolvedDocument& out,
                         Array<PlantGraphProblem>& problems) noexcept;
    // 고른 노드에 볼 것이 있으면 볼 노드로 한다. 문서를 읽지 못하면 다음 프레임에 다시 본다.
    void ViewSelection() noexcept;
    // 읽어 둔 메시나 그림이 낡았으면 다시 계산하게 한다.
    void FollowAssets() noexcept;
    // 밖으로 낸 값이 바뀌었으면 다시 계산하고 줄을 다시 짓는다.
    void FollowParameters() noexcept;
    // Export 노드의 메뉴에 그 노드만 내보내는 항목을 더한다.
    void ExtendNodeMenu(const editor::GraphContextMenuContext& context,
                        ui::MenuBuilder& menu) noexcept;
    // 계산과 내보내기의 문제를 노드와 Messages에 보인다.
    void ShowProblems() noexcept;
    // 자료 표의 탭이 보이는지다.
    bool ShowsTable() const noexcept;
    // 탭이 보이는 동안만 표를 지금 결과에 맞춘다. 안 보이면 표를 비운다.
    void ShowTable() noexcept;
    void Regenerate() noexcept;
    void SetLocked(bool isLocked) noexcept;

    Allocator& allocator_;
    SharedPtr<ui::TextShaper> shaper_;
    const PlantGraphNodeRegistry* nodes_ = nullptr;
    editor::EditorAssetSession* assets_ = nullptr;
    editor::EditDocument* document_ = nullptr;
    ObjectHandle graph_{};
    AssetId asset_{};
    SharedPtr<editor::GraphSessionModel> model_;
    SharedPtr<editor::GraphCanvas> canvas_;
    SharedPtr<editor::GraphPalette> palette_;
    // 팔레트가 글을 빌리므로 팔레트의 내용과 함께 산다.
    Array<nodegraph::GraphActionEntry> paletteEntries_;
    SharedPtr<editor::GraphFindResults> find_;
    UniquePtr<PlantGraphMessages> messages_;
    SharedPtr<editor::MessageLogListView> messagesView_;
    SharedPtr<PlantTableView> table_;
    SharedPtr<editor::PreviewSceneTab> previewScene_;
    SharedPtr<ui::DockManager> docks_;
    SharedPtr<ui::CommandList> commands_;
    // 캔버스 클립보드가 쓰는 조각 글 문맥이다. 캔버스에서 뗀 뒤 놓는다.
    SharedPtr<nodegraph::GraphTextContext> clipboardText_;
    PlantParameterEditing parameters_;
    SharedPtr<PlantParameterNodeLayout> nodeLayout_;
    SharedPtr<PlantParametersLayout> parametersLayout_;
    // 내용이 배치를 빌리므로 내용보다 먼저 만든다.
    editor::InspectorInstanceLayout detailsLayouts_[2];
    editor::InspectorInstanceLayout parametersLayouts_[1];
    editor::AssetDetailsContent details_;
    editor::AssetDetailsContent parametersContent_;
    editor::GraphDetails nodeDetails_;
    UniquePtr<PlantPackageMeshes> meshes_;
    UniquePtr<PlantPackageSurfaces> surfaces_;
    UniquePtr<PlantGraphSession> session_;
    PlantPreview preview_;
    PlantExportView exporting_;
    Guid viewed_{};
    uint64 assetRevision_ = 0;
    // 표에 보인 계산이다. 없으면 0이다.
    uint64 tabledJob_ = 0;
    uint64 shownProblems_ = 0;
    uint64 shownNotes_ = 0;
    bool isSelectionChanged_ = false;
    // 끌기가 끝나면 밖으로 낸 값의 줄을 다시 짓는다.
    bool areRowsStale_ = false;
    bool isParameterDragged_ = false;
    bool isListening_ = false;
    bool isLocked_ = false;
    bool released_ = false;
};

} // namespace rocks::plant
