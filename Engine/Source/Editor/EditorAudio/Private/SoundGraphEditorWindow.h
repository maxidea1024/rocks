#pragma once

#include "Analyzers/SoundAnalyzerFeed.h"
#include "Analyzers/SoundAnalyzersPanel.h"
#include "SoundGraphAssetDropTarget.h"
#include "SoundGraphDetails.h"
#include "SoundGraphEditing.h"
#include "SoundGraphEditorChecker.h"
#include "SoundGraphLiveUpdater.h"
#include "SoundGraphPinValues.h"

#include <Base/Guid.h>
#include <Core/Containers/Array.h>
#include <Core/Math/Vector2.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <EditorFramework/Shell/AssetDetailsExtension.h>
#include <EditorFramework/Shell/AssetEditorExtension.h>
#include <GraphView/GraphAssetField.h>
#include <Inspector/InspectorAssetContext.h>
#include <Object/AssetId.h>
#include <SoundGraphTools/SoundGraphPromote.h>

namespace rocks {

class EditorPackageSet;

} // namespace rocks

namespace rocks::nodegraph {

struct GraphFragment;
struct GraphTextContext;

} // namespace rocks::nodegraph

namespace rocks::soundgraph {

class SoundGraphNodeRegistry;

} // namespace rocks::soundgraph

namespace rocks::ui {

class CommandList;
class CommandSet;
class DockManager;
class Element;
class MenuBuilder;

} // namespace rocks::ui

namespace rocks::editor {

class AssetKindRegistry;
class EditorNotifications;
class GraphCanvas;
class GraphSessionModel;
class GraphVisualRegistry;
class ShellExtensions;
class SoundAnalyzers;
class SoundGraphEditorPreferences;
class SoundGraphMembersView;
class SoundPreviewPlayer;
struct GraphContextMenuContext;
struct PanelSelfCheckContext;

// 창이 여는 문서의 종류다.
enum class SoundGraphEditorKind : uint8 {
    Graph,
    // 재생 명령이 없다.
    Patch
};

// 창 하나를 지을 재료다. 포인터가 가리키는 것은 창 내용의 Release까지 산다.
struct SoundGraphEditorWindowArgs {
    const AssetEditorArgs* editor = nullptr;
    SoundGraphEditorKind kind = SoundGraphEditorKind::Graph;
    SharedPtr<ui::CommandSet> commandSet;
    ShellExtensions* extensions = nullptr;
    soundgraph::SoundGraphNodeRegistry* nodes = nullptr;
    SharedPtr<const GraphVisualRegistry> visuals;
    SoundPreviewPlayer* player = nullptr;
    SoundGraphEditorPreferences* preferences = nullptr;
    // Patch 노드의 에셋을 여는 셸 재료다.
    AssetKindRegistry* kinds = nullptr;
    EditorNotifications* notifications = nullptr;
    // 캔버스의 편집 명령 셋이다(셸의 Generic·GraphEditor).
    const ui::CommandSet* generic = nullptr;
    const ui::CommandSet* graphEditor = nullptr;
};

// SoundGraph·SoundGraphPatch 편집기의 창 내용이다(Docs/Design/AudioSystem 3.60a.4절): 왼쪽
// 위 Members, 왼쪽 아래 Details, 가운데 그래프다. 에셋의 재생은 에셋 목록과 같은
// SoundPreviewPlayer가 맡는다.
//
// 사용 예(편집기 공장):
//   auto window = SharedPtr<SoundGraphEditorWindow>::TryMake(allocator, allocator);
//   if (auto built = window.Value()->Build(args); !built) { ... }
//   content.element = SharedPtr<ui::Element>(window.Value()->Docks());
//   content.release = ...;   // window->Release()
//
// 수명: host가 쥔 release가 이 객체를 쥔다. 캔버스와 명령 목록은 host 메뉴 문맥 때문에 더 오래 살
// 수 있다. Release 뒤의 캔버스에는 모델이 없고 명령은 꺼진다. UI 스레드 전용이다.
class SoundGraphEditorWindow final {
public:
    explicit SoundGraphEditorWindow(Allocator& allocator) noexcept;
    ~SoundGraphEditorWindow() noexcept;

    SoundGraphEditorWindow(const SoundGraphEditorWindow&) = delete;
    SoundGraphEditorWindow& operator=(const SoundGraphEditorWindow&) = delete;

    // 탭과 명령을 짓는다. 오류: 재료가 모자람 InvalidArgument, 셸의 그래프 편집 기반이나 캔버스
    // 명령 셋이 없음 NotReady, 세부 패널·그래프 세션·캔버스·독 영역의 오류. 실패하면 지은 것을
    // 놓는다. 그래프 세션은 창보다 오래 살고 모듈이나 패키지가 닫는다.
    Result<void> Build(const SoundGraphEditorWindowArgs& args) noexcept;

    // 이 에셋의 재생을 멈추고 그래프와 세부 패널을 놓는다. 두 번째부터는 할 일이 없다.
    void Release() noexcept;

    // 밀린 자동 검사, 재생 중인 그래프의 교체와 값 표시, 멤버 목록 갱신을 한다(셸 프레임마다
    // — 3.60a.5, 3.60b.3절).
    void Update() noexcept;
    bool NeedsFrames() const noexcept;

    // Analyzers 탭이다(Patch 창이면 Root가 null).
    const SoundAnalyzersPanel& AnalyzersPanel() const noexcept {
        return analyzersPanel_;
    }

    // Analyzers 탭의 값이다(Patch 창이면 null).
    const SoundAnalyzers* Analyzers() const noexcept {
        return analyzers_.Get();
    }

    // Members 탭이다.
    SoundGraphMembersView* Members() const noexcept {
        return members_.Get();
    }

    // Details 탭이 따라가는 것이다.
    SoundGraphDetails& NodeDetails() noexcept {
        return nodeDetails_;
    }

    SoundGraphPinValues& PinValues() noexcept {
        return values_;
    }

    const SoundGraphLiveUpdater& LiveUpdater() const noexcept {
        return live_;
    }

    const SoundGraphEditorChecker& Checker() const noexcept {
        return checker_;
    }

    const SharedPtr<ui::DockManager>& Docks() const noexcept {
        return docks_;
    }

    const SharedPtr<ui::CommandList>& Commands() const noexcept {
        return commands_;
    }

    // 캔버스의 GraphEditor 명령 목록이다(툴바 Auto Arrange).
    SharedPtr<ui::CommandList> ElementCommands() const noexcept;

    GraphCanvas* Canvas() const noexcept {
        return canvas_.Get();
    }

    AssetId Asset() const noexcept {
        return asset_;
    }

    // 셸 self-test의 내용 검사다: Home, 연결선 모양, 노드 메뉴, 복사·붙여넣기, Auto Arrange,
    // 멤버 만들기, clip 끌어 놓기, 재생·멈춤, 오류 마커를 창 명령으로 돌리고 편집은 되돌린다. 멤버,
    // 끌어 놓기, 오류 마커의 화면은 context.capture로 남긴다. 실패는 Error 로그와 거짓이다.
    bool SelfCheck(const PanelSelfCheckContext& context) noexcept;

private:
    Result<void> BuildGraph(const SoundGraphEditorWindowArgs& args) noexcept;
    Result<void> BuildMembers(const SoundGraphEditorWindowArgs& args) noexcept;
    // 세부 내용을 짓는다(노드 배치를 함께 건다).
    Result<void> BuildDetails(const SoundGraphEditorWindowArgs& args) noexcept;
    // Details가 고른 노드와 멤버를 따라가게 한다.
    Result<void> FollowSelection(const SoundGraphEditorWindowArgs& args) noexcept;
    // Analyzers 탭의 내용과 소리 받기를 잇는다. Patch 창은 할 일이 없다.
    Result<void> BuildAnalyzers(const SoundGraphEditorWindowArgs& args) noexcept;
    // 캔버스에 끌어 놓은 것을 Members 탭과 에셋 놓기로 나눈다.
    Result<void> BuildDrop() noexcept;
    SoundGraphEditTarget EditTarget() const noexcept;
    // clip과 WaveTable bank 핀의 에셋 칸을 만든다.
    Result<GraphAssetField> MakeAssetField(GraphAssetFieldArgs&& args) noexcept;
    // 붙여 넣는 멤버의 겹치는 이름을 새로 짓고 남는 Set을 뺀다.
    void PreparePaste(nodegraph::GraphFragment& fragment) noexcept;
    // 캔버스의 핀·노드 문맥 메뉴에 핀 올리기를 더한다(3.60a.8절).
    void ExtendGraphMenu(const GraphContextMenuContext& context, ui::MenuBuilder& menu) noexcept;
    void AddPinPromotions(ui::MenuBuilder& menu) noexcept;
    void AddNodePromotions(Guid graph, ui::MenuBuilder& menu) noexcept;
    // 메뉴를 연 핀을 올리고 새 노드를 고르고 이름 편집을 연다.
    void PromotePin(soundgraph::SoundGraphPromotion promotion) noexcept;
    // 메뉴를 연 노드들의 이어지지 않은 입력을 올리고 새 노드를 고른다.
    void PromoteNodeInputs(Guid graph, bool shared) noexcept;
    Result<void> BuildDocks(const SoundGraphEditorWindowArgs& args) noexcept;
    Result<void> BuildCommands(const SoundGraphEditorWindowArgs& args) noexcept;
    // 보이는 그래프의 node가 Patch 노드면 참이고 patch에 그 에셋 id를 둔다.
    Result<bool> ReadShownPatch(Guid node, Guid& patch) noexcept;
    // Patch 노드가 부르는 Patch의 편집기를 연다. 다른 노드면 할 일이 없다. 실패는 셸 알림이다.
    void OpenNodeAsset(Guid node) noexcept;
    void NoticeOpenFailed(StringView path, ErrorCode error) noexcept;
    bool SelfCheckView() noexcept;
    bool SelfCheckEdits() noexcept;
    bool SelfCheckMembers(const PanelSelfCheckContext& context) noexcept;
    // Details 탭이 고른 멤버를 보이고 값을 고치는지 본다(SoundGraphDetailsSelfCheck.cpp).
    bool SelfCheckDetails(const PanelSelfCheckContext& context) noexcept;
    // clip을 만들어 그래프에 끌어 놓고 노드 메뉴와 놓인 노드의 화면을 남긴다. self-test
    // 프로젝트에서만 한다.
    bool SelfCheckDrop(const PanelSelfCheckContext& context) noexcept;
    bool SelfCheckPlayback(const PanelSelfCheckContext& context) noexcept;
    // 만든 소리를 분석기에 바로 넣고 화면을 남긴다.
    bool SelfCheckAnalyzers(const PanelSelfCheckContext& context) noexcept;
    // 들리지 않는 낮은 사인파를 출력에 이어 재생하고 연결선에 세기가 보이는 화면을 남긴다. 출력
    // 장치가 없으면 로그만 남기고 참이다.
    bool SelfCheckPlayingWires(const PanelSelfCheckContext& context) noexcept;
    // 노드 메뉴로 displayName 노드를 더하고 그 id를 준다.
    bool AddSelfCheckNode(StringView displayName, Guid& node) noexcept;
    // 보이는 그래프의 노드가 count개가 될 때까지 되돌린다.
    bool UndoToNodeCount(usize count) noexcept;
    // 노드 메뉴로 사인파와 이득을 더해 출력의 두 채널에 잇는다. wire는 사인파의 간선이다. 실패하면
    // 앞의 편집이 남을 수 있다.
    bool AddSelfCheckTone(nodegraph::GraphEdge& wire) noexcept;
    bool SelfCheckDiagnostics(const PanelSelfCheckContext& context) noexcept;
    // 보이는 그래프의 노드 수다. 읽지 못하면 거짓이다.
    bool CountNodes(usize& count) const noexcept;
    bool ReadPositions(Array<Vec2>& positions) const noexcept;
    // 보기 가운데에서 노드 메뉴를 열어 displayName 항목을 고른다.
    bool AddNodeFromMenu(StringView displayName) noexcept;
    // 열린 노드 메뉴에서 displayName 항목을 고른다. 없으면 메뉴를 닫고 거짓이다.
    bool ChooseMenuNode(StringView displayName) noexcept;
    // 모든 노드 아래의 빈 그래프 점이다.
    Vec2 SelfCheckFreeSpot() const noexcept;
    // clip을 빈 점에 놓는다. 노드 메뉴가 열리면 참이다.
    bool SelfCheckDropClip(AssetId clip, bool setValue) noexcept;

    Allocator& allocator_;
    SoundPreviewPlayer* player_ = nullptr;
    EditorPackageSet* packages_ = nullptr;
    const soundgraph::SoundGraphNodeRegistry* nodes_ = nullptr;
    AssetKindRegistry* kinds_ = nullptr;
    InspectorAssetContext assetContext_{};
    EditorNotifications* notifications_ = nullptr;
    SoundGraphEditorKind kind_ = SoundGraphEditorKind::Graph;
    AssetId asset_{};
    AssetDetailsContent details_{};
    // details_를 놓은 뒤 놓는다.
    SoundGraphDetails nodeDetails_;
    SharedPtr<GraphSessionModel> model_;
    SharedPtr<GraphCanvas> canvas_;
    SharedPtr<SoundGraphMembersView> members_;
    SharedPtr<ui::DockManager> docks_;
    SharedPtr<ui::CommandList> commands_;
    // 캔버스 클립보드가 쓰는 조각 글 문맥이다. 캔버스에서 뗀 뒤 놓는다.
    SharedPtr<nodegraph::GraphTextContext> clipboardText_;
    Array<Name> outputTypes_;
    SoundGraphEditorChecker checker_;
    // 재생 중인 그래프에 편집을 반영한다(Patch 창은 쓰지 않는다).
    SoundGraphLiveUpdater live_;
    // 핀 툴팁과 연결선의 값이다.
    SoundGraphPinValues values_;
    SoundGraphEditorPreferences* preferences_ = nullptr;
    // 독 영역의 탭이 쥔 그림이 이 객체보다 오래 살 수 있어 함께 쥔다.
    SharedPtr<SoundAnalyzers> analyzers_;
    SoundAnalyzerFeed analyzerFeed_;
    SoundAnalyzersPanel analyzersPanel_;
    SoundGraphAssetDropTarget assetDrop_;
    // 문맥 메뉴를 연 핀, 고른 노드들, 사용자다. 메뉴 항목이 쓴다.
    soundgraph::SoundGraphPinRef promotePin_;
    Array<Guid> promoteNodes_;
    uint32 promoteUser_ = 0;
    bool released_ = false;
};

} // namespace rocks::editor
