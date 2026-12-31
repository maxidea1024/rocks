#pragma once

#include "../Slots/AnimationSlotSaveQuestion.h"
#include "AnimationGraphChecker.h"
#include "AnimationGraphDetails.h"
#include "Assets/AnimationGraphAssetDropTarget.h"
#include "Live/AnimationGraphLive.h"
#include "Watch/AnimationGraphPoseDrawing.h"

#include <Base/Guid.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <Core/Delegate.h>
#include <Core/Text/Name.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>
#include <EditorFramework/Shell/AssetDetailsExtension.h>
#include <EditorFramework/Shell/AssetEditorExtension.h>
#include <GraphView/GraphTabs.h>
#include <Object/AssetId.h>
#include <Object/ObjectHandle.h>
#include <UiFramework/Notifications/NotificationCompletionState.h>

namespace rocks {

class AnimationDocumentNodeRegistry;
class EditorPackageSet;
class SkeletalMeshComponent;

} // namespace rocks

namespace rocks::nodegraph {

struct GraphTextContext;

} // namespace rocks::nodegraph

namespace rocks::ui {

class BindingManager;
class CommandList;
class CommandSet;
class DockManager;
class Element;
class TextShaper;

} // namespace rocks::ui

namespace rocks::editor {

class AnimationGraphApplying;
class AnimationGraphAssetList;
class AnimationGraphCurvesPanel;
class AnimationGraphEditorNodes;
class AnimationGraphEditorRegistration;
class AnimationGraphLiveCanvas;
class AnimationGraphLiveControl;
class AnimationGraphMembersView;
class AnimationGraphMessages;
class AnimationGraphNodeActions;
class AnimationGraphOuterBox;
class AnimationGraphPoseWatching;
class AnimationGraphPoseWatchPanel;
class AnimationGraphPreferences;
class AnimationGraphPreview;
class AnimationGraphPreviewParameters;
class AnimationGraphSignatures;
class AnimationSlotManagerPanel;
class AssetEditorWindow;
class AnimationSkeletonPreferences;
class AnimationSkeletonTreeTab;
class AssetKindRegistry;
class EditorAssetSession;
class EditorViewportModuleApi;
class GraphCanvas;
class GraphDetails;
class GraphFindResults;
class GraphSessionModel;
class GraphTitleBar;
class GraphVisualRegistry;
class MessageLogListView;
class PreviewSceneTab;
class RelatedAssetBar;
class RelatedAssetHistory;
class ShellExtensions;
struct PanelSelfCheckContext;

// 창 하나를 지을 재료다. 포인터가 가리키는 것은 창의 Release까지 산다.
struct AnimationGraphWindowArgs {
    const AssetEditorArgs* editor = nullptr;
    ShellExtensions* extensions = nullptr;
    // Prepare를 마친 것이다.
    AnimationGraphEditorNodes* nodes = nullptr;
    // 열린 창들의 적용한 서명이다.
    AnimationGraphSignatures* signatures = nullptr;
    // 열린 창들이다. 다른 창의 캐릭터를 볼 때 쓴다. 없으면 Debug Target에 나오지 않는다.
    const AnimationGraphEditorRegistration* windows = nullptr;
    // 노드가 가리키는 에셋을 연다.
    AssetKindRegistry* kinds = nullptr;
    // 열린 창이 나눠 쓰는 사용자 설정이다.
    AnimationGraphPreferences* preferences = nullptr;
    SharedPtr<ui::CommandSet> commandSet{};
    // 캔버스의 편집 명령 셋이다(셸의 Generic과 GraphEditor).
    const ui::CommandSet* generic = nullptr;
    const ui::CommandSet* graphEditor = nullptr;
    // 미리 보기의 조명을 저장하고 Preview Scene Settings 탭을 만드는 모듈이다. 없으면 그 탭이 없다.
    EditorViewportModuleApi* viewports = nullptr;
    // 스켈레톤 보기의 사용자 설정이다. 없으면 처음 값만 보이고 고칠 수 없다.
    AnimationSkeletonPreferences* skeletons = nullptr;
    // 연 에셋의 기록이다. 없으면 관련 에셋 줄이 없다.
    RelatedAssetHistory* relatedAssets = nullptr;
};

// 애니메이션 그래프 편집기의 창 내용이다(Docs/Design/AnimationGraph 24.4–24.7, 23.6, 23.7절):
// 왼쪽의 미리 보기와 Members와 Pose Watch, 가운데 그래프 탭들, 오른쪽 Details와 Preview
// Parameters와 Asset Browser, 닫아 둔 Messages와 Find Results와 Slot Manager와 Curves.
// 고친 그래프를 스스로 검사하고, Compile하거나 저장해야 레벨에 보인다.
//
// 사용 예(편집기 공장):
//   auto window = SharedPtr<AnimationGraphWindow>::TryMake(allocator, allocator);
//   if (auto built = window.Value()->Build(args); !built) { ... }
//   content.element = SharedPtr<ui::Element>(window.Value()->Docks());
//   content.release = ...;   // window->Release()
//
// 수명: host가 쥔 release가 이 객체를 쥔다. 캔버스와 명령 목록은 더 오래 살 수 있다. Release 뒤의
// 캔버스에는 모델이 없고 명령은 꺼진다. UI 스레드 전용이다.
class AnimationGraphWindow final {
public:
    explicit AnimationGraphWindow(Allocator& allocator) noexcept;
    ~AnimationGraphWindow() noexcept;

    AnimationGraphWindow(const AnimationGraphWindow&) = delete;
    AnimationGraphWindow& operator=(const AnimationGraphWindow&) = delete;

    // 탭과 명령을 짓는다. 오류: 재료가 모자람 InvalidArgument, 셸의 그래프 편집 기반이나 명령 셋이
    // 없음 NotReady, 세부 내용, 그래프 세션, 화면 부품의 오류. 실패하면 지은 것을 놓는다.
    Result<void> Build(const AnimationGraphWindowArgs& args) noexcept;

    // 문서와 셸을 쓰는 것을 모두 놓는다. 여러 번 불러도 된다.
    void Release() noexcept;

    // Release가 끝났는지다. 화면 나무가 쥔 창은 놓은 뒤에도 남는다.
    bool IsReleased() const noexcept {
        return released_;
    }

    // 셸 프레임마다 부른다. 바뀐 그래프를 검사하고 미리 보기, 이동 줄, 에셋의 이름, 읽기 전용을
    // 맞춘다.
    void Update() noexcept;

    // 다음 프레임에 할 일이 남았는지다.
    bool NeedsUpdate() const noexcept;

    const SharedPtr<ui::DockManager>& Docks() const noexcept {
        return docks_;
    }

    const SharedPtr<ui::CommandList>& Commands() const noexcept {
        return commands_;
    }

    // 활성 캔버스의 GraphEditor 명령으로 넘기는 목록이다(툴바의 Auto Arrange).
    const SharedPtr<ui::CommandList>& ElementCommands() const noexcept {
        return tabs_.ElementCommands();
    }

    // 그래프 탭들이다. Release 뒤의 캔버스에는 모델이 없다.
    GraphTabs& Tabs() noexcept {
        return tabs_;
    }

    // 활성 캔버스다. Build가 실패한 창이면 null이다.
    GraphCanvas* Canvas() const noexcept {
        return tabs_.HasTabs() ? &tabs_.ActiveCanvas() : nullptr;
    }

    // 활성 캔버스의 이동과 이동 줄이다. Canvas가 있을 때만 부른다.
    GraphNavigator& Navigator() noexcept {
        return tabs_.ActiveTab().Navigator();
    }

    GraphTitleBar* TitleBar() const noexcept {
        return tabs_.ActiveTab().TitleBar().Get();
    }

    GraphFindResults* FindResults() const noexcept {
        return find_.Get();
    }

    const AnimationGraphChecker& Checker() const noexcept {
        return checker_;
    }

    // Build가 성공한 뒤부터 Release까지 있다.
    const SharedPtr<AnimationGraphApplying>& Applying() const noexcept {
        return applying_;
    }

    AnimationGraphMembersView* Members() const noexcept {
        return members_.Get();
    }

    // 미리 보기다. Release 뒤에도 있지만 재생하지 않는다.
    const SharedPtr<AnimationGraphPreview>& Preview() const noexcept {
        return preview_;
    }

    // 툴바 오른쪽 끝에 놓는 관련 에셋 줄이다(Docs/Design/AnimationBlend 10.11.7절). 기록이나 종류
    // 등록부가 없거나, Build 전이거나 Release 뒤면 null이다.
    const SharedPtr<RelatedAssetBar>& RelatedAssets() const noexcept {
        return relatedAssets_;
    }

    // Preview Parameters 탭이다. Release 뒤에는 줄이 없다.
    AnimationGraphPreviewParameters* PreviewParameters() const noexcept {
        return previewParameters_.Get();
    }

    // Curves 탭이다. Release 뒤에는 줄이 없다.
    AnimationGraphCurvesPanel* Curves() const noexcept {
        return curves_.Get();
    }

    // Skeleton Tree 탭이다. Release 뒤에도 요소는 남지만 비어 있다.
    AnimationSkeletonTreeTab* SkeletonTree() const noexcept {
        return skeletonTree_.Get();
    }

    // Pose Watch 탭이다. Release 뒤에는 줄이 없다.
    AnimationGraphPoseWatchPanel* PoseWatch() const noexcept {
        return poseWatch_.Get();
    }

    // 지켜보는 자세들이다. Release 뒤에도 있지만 비어 있다.
    const SharedPtr<AnimationGraphPoseWatching>& Watching() const noexcept {
        return watching_;
    }

    // 시험이 선의 상한을 줄여 부른다.
    AnimationGraphPoseDrawing& PoseDrawing() noexcept {
        return poseDrawing_;
    }

    // Preview Scene Settings 탭의 Preview In 묶음이다. 그 탭이 없으면 null이다.
    const SharedPtr<AnimationGraphOuterBox>& OuterBox() const noexcept {
        return outerBox_;
    }

    // 노드와 선에 보이는 실행 상태다. Release 뒤에는 비어 있다.
    const AnimationGraphLive& Live() const noexcept {
        return live_;
    }

    // 볼 대상을 고르고 도는 그래프를 조작한다. Release 뒤에도 있지만 아무 일도 하지 않는다.
    const SharedPtr<AnimationGraphLiveControl>& LiveControl() const noexcept {
        return liveControl_;
    }

    // 미리 보기의 캐릭터와 이 그래프를 재생하는 역할을 visitor에 준다. 오류: 놓은 뒤이거나 장면이
    // 없음 NotReady, World의 오류.
    Result<void> VisitPreview(const Delegate<void(SkeletalMeshComponent&, SkeletalMeshGraphRole)>&
                                  visitor) const noexcept;

    // 이 창의 그래프 에셋과 그 미리 보기 사본이다. 미리 보기가 바깥 그래프를 재생하면 그 Layer의
    // 자리이고, 아니면 가장 바깥이다. 다음 진행까지 유효하다.
    AnimationGraphTracedPlace TracedPlace() const noexcept;

    // 에셋의 지금 이름을 out에 쓴다. 오류: 놓은 뒤 NotReady, ReadAssetName의 오류.
    Result<void> ReadName(String& out) const noexcept;
    // 미리 보기가 재생하는 바깥 그래프의 이름을 out에 쓴다. 재생하지 않으면 비운다. 오류:
    // ReadName과 같다.
    Result<void> ReadOuterName(String& out) const noexcept;

    // tab의 캔버스에 실행 상태를 잇는 것이다. 없으면 null이다.
    AnimationGraphLiveCanvas* LiveCanvas(const GraphTab& tab) const noexcept;

    // 노드 메뉴의 명령이다. Build가 성공한 뒤부터 있다.
    AnimationGraphNodeActions* NodeActions() const noexcept {
        return actions_.Get();
    }

    MessageLogListView* Messages() const noexcept {
        return messagesView_.Get();
    }

    // Slot Manager 탭의 내용이다. Release 뒤에도 있지만 아무 일도 하지 않는다.
    const SharedPtr<AnimationSlotManagerPanel>& SlotManager() const noexcept {
        return slotManager_;
    }

    // 저장 전의 물음이다.
    AnimationSlotSaveQuestion& SaveQuestion() noexcept {
        return saveQuestion_;
    }

    // 쓰는 슬롯이 스켈레톤의 파일에 아직 없으면 그것을 먼저 저장할지 묻는다
    // (AssetEditorContent::confirmSave). 오류: 놓은 뒤 NotReady.
    Result<void> AskBeforeSave(AssetEditorCloseReply&& reply) noexcept;

    // Slot Manager를 열거나 앞으로 가져와 슬롯을 고른다. None이면 고르지 않는다.
    void OpenSlotManager(Name slot) noexcept;

    // 셸 self-test가 부르는 창의 검사다(24.9절). 맞지 않는 것마다 Error 로그를 남기고 거짓이다.
    bool SelfCheck(const PanelSelfCheckContext& context) noexcept;

    // 고른 노드나 멤버를 따라가는 Details다. 세부 내용이 대상을 바꾸지 못하면 null이다.
    GraphDetails* NodeDetails() const noexcept {
        return nodeDetails_.Following();
    }

private:
    Result<void> BuildDetails(const AnimationGraphWindowArgs& args) noexcept;
    // 그래프 세션을 열고 첫 탭을 만든다.
    Result<void> BuildGraph(const AnimationGraphWindowArgs& args) noexcept;
    // 탭 하나의 캔버스에 이 창의 것을 단다.
    Result<void> EquipTab(GraphTab& tab) noexcept;
    void StripTab(GraphTab& tab) noexcept;
    // Details와 Members와 찾기를 활성 캔버스에 맞춘다.
    void FollowActiveCanvas() noexcept;
    void OnGraphSelectionChanged() noexcept;
    // 검사기를 켜고 첫 검사를 한다.
    Result<void> BuildChecker(const AnimationGraphWindowArgs& args) noexcept;
    // 찾기를 활성 캔버스에 잇는다.
    Result<void> BuildFind(const AnimationGraphWindowArgs& args) noexcept;
    // Members 탭과 에셋을 놓는 것을 짓는다. 둘의 끌어 놓기는 EquipTab이 단 처리기가 받는다.
    Result<void> BuildMembers(const AnimationGraphWindowArgs& args) noexcept;
    Result<void> BuildMessages(const AnimationGraphWindowArgs& args) noexcept;
    Result<void> BuildPreview(const AnimationGraphWindowArgs& args) noexcept;
    Result<void> BuildSlotManager(const AnimationGraphWindowArgs& args) noexcept;
    // 그래프가 지금 고른 스켈레톤이다. 읽을 수 없으면 앞의 것을 둔다.
    void ShowSkeletonSlots() noexcept;
    Result<void> BuildDocks(const AnimationGraphWindowArgs& args) noexcept;
    // Asset Browser 탭을 Preview Parameters 뒤에 둔다. 셸에 선택기가 없으면 그 탭도 없다.
    Result<void> BuildAssetList(const AnimationGraphWindowArgs& args,
                                ui::DockManager& area) noexcept;
    // 탭들의 기본 자리다.
    Result<void> PlaceTabs(ui::DockManager& area) noexcept;
    // Preview Scene Settings 탭을 Details 뒤에 둔다. 설정 위에 Preview In 묶음을 놓는다.
    // Skeleton Tree 탭을 등록한다.
    Result<void> BuildSkeletonTree(const AnimationGraphWindowArgs& args,
                                   ui::DockManager& area) noexcept;
    Result<void> BuildPreviewScene(const AnimationGraphWindowArgs& args,
                                   ui::DockManager& area) noexcept;
    Result<void> BuildCurves(const AnimationGraphWindowArgs& args) noexcept;
    // 첫 탭 뒤에 지켜보기를 시작하고 그 탭을 짓는다.
    Result<void> BuildPoseWatch(const AnimationGraphWindowArgs& args) noexcept;
    // 지켜보기를 맞추고, 보이는 Pose Watch 탭을 맞춘다.
    void UpdatePoseWatch() noexcept;
    bool NeedsPoseWatch() const noexcept;
    // graph를 보일 탭에서 node를 고르고 보인다.
    void RevealNode(Guid graph, Guid node) noexcept;
    // 보이는 Curves 탭을 맞춘다. 탭이 닫히면 덮은 값을 모두 푼다.
    void UpdateCurves() noexcept;
    bool NeedsCurves() const noexcept;
    // viewport의 메뉴가 그 탭을 열게 한다.
    void ConnectPreviewScene() noexcept;
    void ReleasePreview() noexcept;
    // 미리 보기의 캐릭터가 진행할 때마다 실행 상태를 옮겨 적는다.
    void TakeLive(SkeletalMeshComponent& mesh) noexcept;
    // 따라 하는 캐릭터와 그 안의 이 그래프의 경로를 visitor에 준다. 오류: LiveControl의
    // VisitTarget.
    Result<void> VisitFollowed(const Delegate<void(const SkeletalMeshComponent&, StringView path)>&
                                   visitor) const noexcept;
    // 볼 대상을 고르는 것을 만든다. 첫 탭보다 먼저다.
    Result<void> BuildLive(const AnimationGraphWindowArgs& args) noexcept;
    // 적용한 프로그램을 적고, 실행 상태를 보이는 캔버스들에 보인다.
    void ShowLive() noexcept;
    bool NeedsLive() const noexcept;
    // Members와 Details가 그래프의 선택을 따라가게 한다.
    Result<void> FollowSelection(const AnimationGraphWindowArgs& args) noexcept;
    // 에셋을 적용한 상태로 붙잡는다.
    Result<void> BuildApplying(const AnimationGraphWindowArgs& args) noexcept;
    Result<void> BuildNodeActions(const AnimationGraphWindowArgs& args) noexcept;
    // 명령 목록을 만든다. 캔버스의 메뉴에 더하는 것은 EquipTab이 단 처리기가 한다.
    Result<void> BuildCommands(const AnimationGraphWindowArgs& args) noexcept;
    // 새로 검사했으면 진단을 노드와 Messages에 보인다.
    void ShowCheck() noexcept;
    // Messages 탭을 앞에 띄운다.
    void OpenMessages() noexcept;
    // 노드들을 Find Results에 보이고 그 탭을 앞에 띄운다.
    void ShowReferences(Span<const Guid> nodes) noexcept;
    // 색인이 바뀌었으면 이동 줄의 첫 조각을 에셋의 지금 이름으로 바꾼다.
    void ShowAssetName() noexcept;
    // tab에서 두 번 누른 노드다. 하위 그래프로 들어가거나 가리키는 에셋을 연다. 상태 하나를
    // 가리키는 별칭은 그 상태를 고르고 보인다.
    void OpenNode(GraphTab& tab, Guid node) noexcept;
    // canvas에 보이는 별칭 node가 가리키는 하나뿐인 상태다. 아니면 빈 id다. 오류: 문서를 읽을 수
    // 없음, 할당 실패.
    Result<Guid> ReadAliasedState(const GraphCanvas& canvas, Guid node) const noexcept;
    void OpenAsset(AssetId asset) noexcept;
    void NotifyOpenFailed(StringView name, ErrorCode error) noexcept;
    void Notify(Text&& text, Text&& detail, ui::NotificationCompletionState state) noexcept;
    // 하지 못한 일을 창 알림으로 보인다. detail은 비어 있을 수 있다.
    void NotifyProblem(Text&& text, Text&& detail) noexcept;

    Allocator& allocator_;
    const AnimationDocumentNodeRegistry* documents_ = nullptr;
    AssetKindRegistry* kinds_ = nullptr;
    EditorAssetSession* assets_ = nullptr;
    AssetEditorWindow* window_ = nullptr;
    SharedPtr<ui::TextShaper> shaper_;
    AssetId asset_{};
    ObjectHandle object_{};
    AssetDetailsContent details_{};
    // details_를 놓은 뒤 놓는다.
    AnimationGraphDetails nodeDetails_;
    SharedPtr<GraphSessionModel> model_;
    // 캔버스들의 클립보드가 쓴다. 캔버스에서 뗀 뒤 놓는다.
    SharedPtr<nodegraph::GraphTextContext> clipboardText_;
    // EquipTab의 재료다.
    SharedPtr<const GraphVisualRegistry> visuals_;
    const ui::CommandSet* generic_ = nullptr;
    const ui::CommandSet* graphEditor_ = nullptr;
    const ui::BindingManager* bindings_ = nullptr;
    // 탭의 처리기들이 쥔 것보다 오래 산다.
    AnimationGraphLive live_;
    SharedPtr<AnimationGraphLiveControl> liveControl_;
    // 캔버스와 Pose Watch 탭이 함께 쥔다.
    SharedPtr<AnimationGraphPoseWatching> watching_;
    // 지켜보는 자세를 viewport에 그린다. 미리 보기보다 먼저 멈춘다.
    AnimationGraphPoseDrawing poseDrawing_;
    // 탭마다 하나다. EquipTab이 더하고 StripTab이 뺀다.
    Array<SharedPtr<AnimationGraphLiveCanvas>> liveCanvases_;
    GraphTabs tabs_;
    SharedPtr<GraphFindResults> find_;
    SharedPtr<AnimationGraphMembersView> members_;
    AnimationGraphAssetDropTarget assetDrop_;
    // 셸에 선택기가 없으면 null이다.
    SharedPtr<AnimationGraphAssetList> assetList_;
    AnimationGraphChecker checker_;
    // 목록은 탭 생성기가 쥐어 더 오래 산다. 떼고 나서 놓는다.
    UniquePtr<AnimationGraphMessages> messages_;
    SharedPtr<MessageLogListView> messagesView_;
    SharedPtr<AnimationSlotManagerPanel> slotManager_;
    AnimationSlotSaveQuestion saveQuestion_;
    SharedPtr<AnimationGraphApplying> applying_;
    SharedPtr<AnimationGraphNodeActions> actions_;
    SharedPtr<AnimationGraphPreview> preview_;
    // 아래의 넷은 미리 보기보다 먼저 놓는다.
    SharedPtr<AnimationGraphPreviewParameters> previewParameters_;
    SharedPtr<AnimationGraphCurvesPanel> curves_;
    SharedPtr<AnimationGraphOuterBox> outerBox_;
    SharedPtr<PreviewSceneTab> previewScene_;
    SharedPtr<AnimationSkeletonTreeTab> skeletonTree_;
    // preview_의 화면을 읽는다. Release가 먼저 놓는다.
    SharedPtr<RelatedAssetBar> relatedAssets_;
    SharedPtr<AnimationGraphPoseWatchPanel> poseWatch_;
    // 지난 갱신 때 Pose Watch 탭이 보였는지다.
    bool isPoseWatchShown_ = false;
    SharedPtr<ui::DockManager> docks_;
    SharedPtr<ui::CommandList> commands_;
    // 마지막으로 보인 검사의 번호와 진단의 번호다.
    uint64 shownCheck_ = 0;
    uint64 shownDiagnostics_ = 0;
    // 이동 줄의 이름을 읽은 때의 색인 세대다.
    uint64 namedRevision_ = 0;
    bool isNamed_ = false;
    // 마지막으로 본 Curves 탭이 열려 있었는지다.
    bool areCurvesOpen_ = false;
    bool released_ = false;
};

} // namespace rocks::editor
