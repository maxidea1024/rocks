#pragma once

#include <EditorFramework/Shell/AssetDetailsExtension.h>
#include <EditorFramework/Shell/AssetDetailsLayout.h>
#include <EditorFramework/Shell/AssetEditorExtension.h>

#include "Functions/MaterialSubject.h"
#include "GraphTools/MaterialNodeReveal.h"
#include "Preview/MaterialSettingsOpener.h"

#include <Base/Guid.h>
#include <Core/Containers/Array.h>
#include <Core/Math/Vector2.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Optional.h>
#include <Localization/Text.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <Core/Text/StringView.h>
#include <EditorBackend/GraphEditing/GraphNodePlace.h>
#include <GraphView/GraphHit.h>
#include <GraphView/GraphNavigator.h>
#include <MaterialCompiler/MaterialTranslationTarget.h>
#include <Object/AssetId.h>

namespace rocks {

class EditorPackageSet;
class MaterialCookCatalog;
struct FieldValue;

} // namespace rocks

namespace rocks::nodegraph {

struct GraphFragment;
class NodeTypeRegistry;
struct GraphTextContext;

} // namespace rocks::nodegraph

namespace rocks::material {

class MaterialNodeCatalog;

} // namespace rocks::material

namespace rocks::ui {
class BindingManager;
class CommandList;
class CommandSet;
class DockManager;
class Element;
class MenuBuilder;
class TextShaper;
class UiTimer;
} // namespace rocks::ui

namespace rocks::editor {

class AssetEditorWindow;
class EditCommands;
class EditDocument;
class EditorAssetSession;
class EditorNotifications;
class EditorViewportModuleApi;
class GraphCanvas;
class GraphTitleBar;
class GraphDetails;
class GraphFindResults;
class GraphNodeEditing;
struct GraphNodePropertyChange;
class GraphSessionModel;
class GraphVisualRegistry;
class MaterialApplyFlow;
class MaterialAssetDropTarget;
class MaterialCallGuard;
class MaterialAssetTitles;
class MaterialCallPins;
class MaterialCodeTab;
class MaterialDiagnosis;
class MaterialEditorPreferences;
class MaterialFindWords;
class MaterialFunctionDeleteQuestion;
class MaterialFunctionStandIn;
class MaterialGraphTools;
class MaterialNodeActions;
class MaterialNodeAssets;
class MaterialNodeFavorites;
class MaterialNodeOpener;
class MaterialNodePreviewBundles;
class MaterialNodePreviews;
class MaterialNodeViewing;
class MaterialOverviewTab;
class MaterialRerouteTab;
class MaterialDraftValues;
class MaterialPalette;
class MaterialPaletteFeed;
class MaterialParameterGroups;
class MaterialParametersTab;
class MaterialPinPresenter;
class MaterialPlatformChoice;
class MaterialPlatformCode;
class MaterialPlatformStatsPanel;
class MaterialPlatformStatsTab;
class MaterialLayersTab;
class MaterialPreview;
class MaterialPrimitiveDataTab;
class MaterialStatsListing;
class MaterialUsageLayout;
struct MaterialApplyErrors;
struct MaterialDiagnosisChange;
struct MaterialPlatforms;
class MessageLogListView;
class PreviewSceneTab;
class ShellExtensions;
struct CommandResult;
struct GraphContextMenuContext;
struct PanelSelfCheckContext;

// 머티리얼 편집기 창 하나를 지을 재료다. editor는 host의 공장 인자, commandSet은 편집기 명령 셋
// (Strata.MaterialEditor — 창 명령 목록이 공유 소유로 쥔다), extensions는 세부 공장(Inspector),
// registry는 그래프 결합의 노드 종류 등록부(편집기 catalog — 결과 노드 종류 이름이 없으면 Build가
// Error와 NotReady), generic·graphEditor는 캔버스 명령 셋(셸이 늘 등록한다 — 없으면 Build가
// NotReady)이다. 포인터 재료는 창 내용의 release까지 산다.
struct MaterialEditorWindowArgs {
    const AssetEditorArgs* editor = nullptr;
    SharedPtr<ui::CommandSet> commandSet;
    ShellExtensions* extensions = nullptr;
    nodegraph::NodeTypeRegistry* registry = nullptr;
    // registry와 같은 catalog의 노드 정의다(없으면 Build InvalidArgument).
    const material::MaterialNodeCatalog* nodes = nullptr;
    // registry를 가진 catalog다(없으면 Build InvalidArgument).
    const MaterialCookCatalog* catalog = nullptr;
    // 진단이 쓸 번역 대상이다(11.2절 MES1). 없으면 Stats 탭이 진단하지 못한다고 알린다.
    Optional<material::MaterialTranslationTarget> target{};
    // 노드 그림의 번역 대상, 셰이더를 만들 형식(렌더러의 것 — 부르는 동안만 빌린다)과 컴파일을 맡길
    // 곳이다. 하나라도 없으면 노드에 그림이 없다(12.5b절).
    Optional<material::MaterialTranslationTarget> nodeTarget{};
    StringView nodeFormatId{};
    MaterialNodePreviewBundles* previewBundles = nullptr;
    // 캔버스 그래프 색 테이블이다(ME1c2b 세부 5 — 없으면 Build InvalidArgument).
    SharedPtr<const GraphVisualRegistry> visuals;
    const ui::CommandSet* generic = nullptr;
    const ui::CommandSet* graphEditor = nullptr;
    // 키로 노드를 만드는 셋과 그 단축키다(9.2절 MEN4 — 없으면 그 키를 쓰지 않는다).
    SharedPtr<const ui::CommandSet> nodeCommands{};
    ui::BindingManager* bindings = nullptr;
    // 미리보기 사용자 설정이다(6.3절 7 — 없으면 Build InvalidArgument).
    MaterialEditorPreferences* preferences = nullptr;
    // 창들이 나눠 쓰는 즐겨 찾는 노드다(없으면 Favorites 분류와 그 명령이 없다).
    MaterialNodeFavorites* favorites = nullptr;
    // Platform Stats가 견주는 형식과 창들이 나눠 쓰는 고르기다(14.6절). 하나라도 없으면 그 탭이
    // 견주지 못한다고 알린다. platformChoice는 창보다 오래 산다.
    SharedPtr<const MaterialPlatforms> platforms{};
    MaterialPlatformChoice* platformChoice = nullptr;
    // 미리보기에서 바꾼 조명을 저장하고 Preview Scene Settings 탭의 내용을 만드는 모듈이다(없으면
    // 바꾼 조명은 그 창에만 남고 탭이 없다).
    EditorViewportModuleApi* viewports = nullptr;
    // 머티리얼 편집기 설정 화면을 여는 함수다(12.5c절 MED58 — 없거나 비면 Settings 항목이 없다).
    // 창보다 오래 산다.
    const MaterialSettingsOpener* openSettings = nullptr;
    // 노드의 에셋을 열지 못했다는 알림이다(없으면 로그만). 창보다 오래 산다.
    EditorNotifications* notifications = nullptr;
    // 다른 머티리얼 편집기 창의 노드를 보인다(없으면 함수만 연다). 창보다 오래 산다.
    const MaterialNodeReveal* reveal = nullptr;
};

// 머티리얼 편집기 창 내용이다(Docs/Design/MaterialEditor 5.8절 ME1c1 — UE FMaterialEditor의 탭
// 탭). 독 영역 하나에 Viewport(미리보기 — 6장)·Details(Inspector 세부 공장 — 머티리얼 객체)·
// Graph(그래프 세션 캔버스)·Palette(9장)·Find Results(10장)·Stats(11장)·
// Preview Scene Settings(12.5a절)·Parameters·Nodes Overview(13.5절)·Named Reroutes·
// Custom Primitive Data(13.6절)·Layer Parameters(15.8절 — 머티리얼만) 탭을
// 등록하고 기본 배치(왼쪽 기둥 0.25 — 위 Viewport·아래 Details 1:1, 가운데 Graph, 오른쪽 옆줄에
// 접은 Palette· Named Reroutes, Viewport·Graph 탭 줄 숨김, Graph 아래 Stats)로 연다. Find Results는
// 닫혀 있고, 열면 Stats와 같은 자리다. Preview Scene Settings와 Custom Primitive Data와
// Layer Parameters도 닫혀 있고, 열면 Details와 같은 자리다. Parameters와 Nodes Overview는 Details
// 뒤에 열려 있다. Release는 캔버스 모델·세부 내용을 놓는다(그 뒤 문서·명령·객체를 쓰지 않는다 —
// AssetEditorContent 계약). 소유 스레드 전용이다.
//
// 클립보드(5.8절 ME1c2b 세부 6): 창이 조각 JSON 문맥(에셋 Registry의 Name pool·Registry·접근
// 문맥)을 쥐고 캔버스에 OS 클립보드로 단다(출처는 그래프 세션의 에셋 id). 결과 노드는 정의에
// 복제 능력이 없어 Copy가 빼고 붙여넣기가 거부한다(세부 7 — UE CanDuplicateNode 거짓).
//
// Details 대상(7.3절 6): 캔버스에서 고른 노드의 속성이다. 고른 것이 없거나 결과 노드가 들어 있으면
// 머티리얼이다. 선택 통지 다음 프레임에 바꾼다. Nodes Overview에서 고른 노드는 다음 선택까지
// 캔버스의 선택보다 먼저다.
//
// 수명: 독 영역·탭 내용은 창이 쥔다(탭 생성기가 내용 SharedPtr과 세부 내용의 lease를 쥔다 — 창이
// 부서질 때까지 Inspector 코드를 보존한다). 이 객체는 host가 쥔 release가 쥐고 release 뒤 부서진다.
// 창 명령 목록은 host 메뉴 문맥이 창이 닫힐 때까지 쥐므로 이 객체를 잡지 않는다(캔버스를 약하게
// 잡는다 — MaterialEditorCommands.h).
class MaterialEditorWindow final {
public:
    explicit MaterialEditorWindow(Allocator& allocator) noexcept;
    ~MaterialEditorWindow() noexcept;

    MaterialEditorWindow(const MaterialEditorWindow&) = delete;
    MaterialEditorWindow& operator=(const MaterialEditorWindow&) = delete;

    // 탭을 짓는다. 오류: 그래프 기반(graphs·graphCommands)이나 명령 셋(generic·graphEditor)이
    // 없음 NotReady, 재료가 모자람 InvalidArgument, 세부 공장·그래프 세션·모델·캔버스·독 영역의
    // 오류(지은 내용·모델은 놓는다 — 그래프 세션은 남는다: 세션은 창보다 오래 살고 패키지 닫기나
    // 모듈 Shutdown이 닫는다, 5.1절). 에셋 세션(editor->details.assets)이 없으면 InvalidArgument,
    // 그 Registry에 Name pool이 없으면 NotReady다(클립보드 문맥 — ME1c2b 세부 6). 결과 노드가 없는
    // 그래프는 열고 Warning 한 줄이다(MED12). 미리보기 장면을 만들지 못해도 연다(안내 글과 로그).
    Result<void> Build(const MaterialEditorWindowArgs& args) noexcept;

    // 캔버스 클립보드 문맥을 떼고 캔버스 모델과 세부 내용을 놓는다(한 번 — 두 번째는 아무것도
    // 하지 않는다). 캔버스는 탭 생성기가 쥐어 이 창보다 오래 살 수 있으므로 문맥을 먼저 뗀다.
    void Release() noexcept;

    const SharedPtr<ui::DockManager>& Docks() const noexcept {
        return docks_;
    }

    GraphCanvas* Canvas() const noexcept {
        return canvas_.Get();
    }

    // Details 탭 내용이다(Inspector 세부 — 시험·self-test).
    const SharedPtr<ui::Element>& Details() const noexcept {
        return details_.element;
    }

    // 결과 노드와 속성 노드의 핀 모양이다(8장 — 시험·self-test).
    const MaterialPinPresenter* Pins() const noexcept {
        return pins_.Get();
    }

    // Details가 보이는 노드의 대리 편집이다(시험 — 세부 공장이 대상을 바꾸지 못하면 null).
    GraphNodeEditing* NodeDetails() const noexcept;

    // Details가 고른 노드를 보이는지다(거짓이면 머티리얼).
    bool IsShowingNodes() const noexcept;

    // 미룬 Details 바꾸기와 다시 읽기를 지금 한다(프레임 없는 시험·self-test).
    void FlushDetails() noexcept;

    // 적용한 상태와 Live Update다(명령·셸 연결점이 약하게 잡는다 — 12.4절).
    const SharedPtr<MaterialApplyFlow>& Applying() const noexcept {
        return apply_;
    }

    // 노드 그림이다(그릴 수 없는 실행이면 null — 시험·self-test).
    const SharedPtr<MaterialNodePreviews>& NodePreviews() const noexcept {
        return nodePreviews_;
    }

    // 뷰포트로 보는 노드를 고르는 부품이다(시험·self-test).
    const SharedPtr<MaterialNodeViewing>& NodeViewing() const noexcept {
        return viewing_;
    }

    // Viewport 탭의 미리보기다(툴바 묶음·시험).
    const SharedPtr<MaterialPreview>& Preview() const noexcept {
        return preview_;
    }

    // 그래프 정리 도구다(시험·self-test).
    const SharedPtr<MaterialGraphTools>& GraphTools() const noexcept {
        return tools_;
    }

    // Preview Scene Settings 탭이다(뷰포트 모듈이 없으면 null — 시험·self-test).
    PreviewSceneTab* PreviewScene() const noexcept {
        return previewScene_.Get();
    }

    // Parameters 탭이다(세부 공장이 대상을 바꾸지 못하면 null — 시험·self-test).
    MaterialParametersTab* Parameters() const noexcept {
        return parameters_.Get();
    }

    // Custom Primitive Data 탭이다(시험·self-test).
    MaterialPrimitiveDataTab* PrimitiveData() const noexcept {
        return primitiveData_.Get();
    }

    // Layer Parameters 탭이다(함수 창이거나 번역 재료가 없으면 null — 시험·self-test).
    MaterialLayersTab* Layers() const noexcept {
        return layers_.Get();
    }

    // Nodes Overview 탭이다(시험·self-test).
    MaterialOverviewTab* Overview() const noexcept {
        return overview_.Get();
    }

    // HLSL Code 탭이다(시험·self-test).
    MaterialCodeTab* Code() const noexcept {
        return code_.Get();
    }

    // Platform Stats 탭이다(시험·self-test).
    MaterialPlatformStatsTab* PlatformStats() const noexcept;

    // Named Reroutes 탭이다(시험·self-test).
    MaterialRerouteTab* Reroutes() const noexcept {
        return reroutes_.Get();
    }

    // 캔버스의 선택은 그대로 두고 place의 노드를 Details에 보인다. 다음에 선택이 바뀌거나 그 노드가
    // 사라지면 선택으로 돌아간다. 뒤에 있는 Details 탭은 깜빡이기만 한다.
    void ShowNodeInDetails(const GraphNodePlace& place) noexcept;

    // 이 창이 고치는 에셋이다.
    AssetId Asset() const noexcept {
        return asset_;
    }

    // Graph 탭을 앞에 내고 node가 든 그래프로 옮겨 그 노드를 고르고 가운데에 둔다. 노드가 없거나
    // 문서를 읽을 수 없으면 거짓이다.
    bool RevealNode(Guid node) noexcept;

    // Palette 탭의 내용이다(시험·self-test).
    MaterialPalette* Palette() const noexcept;

    // Find Results 탭의 내용이다(시험·self-test).
    GraphFindResults* Find() const noexcept {
        return find_.Get();
    }

    // Stats 탭의 목록과 그 진단이다(시험·self-test — 번역 대상이 없으면 진단은 null이다).
    MessageLogListView* Stats() const noexcept {
        return statsView_.Get();
    }

    const MaterialDiagnosis* Diagnosis() const noexcept {
        return diagnosis_.Get();
    }

    // 셸 프레임마다 부른다. 읽기 전용 여부를 캔버스에 맞추고, 필요하면 그래프를 다시 진단하거나
    // 셰이더 오류를 다시 고른다. Live Update가 꺼져 있으면 그래프를 다시 진단하지 않는다(MED31).
    void Update() noexcept;
    // 다음 Update가 진단할지다. 끄는 동안에는 거짓이고, 그 끝이 프레임을 부른다.
    bool NeedsDiagnosis() const noexcept;

    // 다음 Update가 할 일이 있는가다(진단, 노드 그림, Parameters·Custom Primitive Data·Layer
    // Parameters· Nodes Overview·Named Reroutes·HLSL Code·Platform Stats 탭).
    bool NeedsFrames() const noexcept;

    // 창 명령 목록이다(편집기 셋 — Home·연결선 Curve·Line·Search, 5.8절 ME1c2 세부 3).
    const SharedPtr<ui::CommandList>& Commands() const noexcept {
        return commands_;
    }

    // 캔버스 GraphEditor 목록이다(host가 메뉴·툴바 문맥에만 단다 — ME1c2 세부 4).
    SharedPtr<ui::CommandList> ElementCommands() const noexcept;

    // 셸 self-test 내용 검사다(5.8절 ME1c2 세부 9): Home이 결과 노드 하나를 골라 가운데에 두고
    // 배율을 지키는지, Line·Curve 명령이 연결선 모양과 체크를 바꾸는지, 툴바 Auto Arrange(캔버스
    // GraphEditor 목록)가 배치를 바꾸고 undo 하나로 되돌아가는지, 클립보드(ME1c2b2 — 메모리
    // 대역으로 바꿔 OS 클립보드를 건드리지 않는다)가 노드 하나를 복사·붙여넣고 결과 노드는 빼는지
    // 본다. 읽기 전용 문서(ME1b4a — /Engine 에셋)면 Home·연결선 모양 뒤 편집 대신 읽기 전용 검사를
    // 한다. 먼저 미리보기를 확인하고 캡처한다(6.5절). 실패는 Error 로그와 거짓이다.
    bool SelfCheck(const PanelSelfCheckContext& context) noexcept;

    // 이 창이 고치는 에셋의 종류다(Build 뒤).
    MaterialSubjectKind SubjectKind() const noexcept {
        return subjectKind_;
    }

private:
    // 함수나 레이어를 고치는 창인지다(15.6절).
    bool IsFunctionWindow() const noexcept {
        return IsFunctionSubject(subjectKind_);
    }

    Result<void> ReadSubjectKind(EditorPackageSet& packages, ObjectHandle object) noexcept;
    Result<void> BuildGraph(const MaterialEditorWindowArgs& args) noexcept;
    // Palette를 짓고 노드 메뉴에 함수 항목을 잇는다.
    Result<void> BuildPalette(const MaterialEditorWindowArgs& args) noexcept;
    // 찾기 화면을 짓는다(MaterialEditorWindowFind.cpp).
    Result<void> BuildFind(const MaterialEditorWindowArgs& args) noexcept;
    // 찾기 화면에서 검색 글과 캔버스를 뗀다.
    void ReleaseFind() noexcept;
    // Stats 탭의 목록과 진단을 짓는다(MaterialEditorWindowStats.cpp).
    Result<void> BuildStats(const MaterialEditorWindowArgs& args) noexcept;
    // Stats 목록에서 진단을 뗀다.
    void ReleaseStats() noexcept;
    // 노드 그림을 만든다(MaterialEditorWindowNodePreviews.cpp). 이 실행이 그릴 수 없으면 Info
    // 로그를 남기고 그림 없이 연다.
    Result<void> BuildNodePreviews(const MaterialEditorWindowArgs& args) noexcept;
    // 캔버스에서 그림을 떼고 셰이더와 텍스처를 놓는다.
    void ReleaseNodePreviews() noexcept;
    // 노드 메뉴에 Enable·Disable Realtime Preview를 더한다. 그림이 없는 노드에는 더하지 않는다.
    static void AddRealtimePreviewEntry(const WeakPtr<GraphCanvas>& weak,
                                        const GraphContextMenuContext& context,
                                        ui::MenuBuilder& menu) noexcept;
    // 뷰포트로 보는 노드와 노드 메뉴의 항목을 잇는다(MaterialEditorWindowNodeViewing.cpp).
    Result<void> BuildNodeViewing(const MaterialEditorWindowArgs& args) noexcept;
    void ReleaseNodeViewing() noexcept;
    // 함수 창이 고른 노드가 없을 때 보일 출력이다: current가 아직 있으면 그대로, 아니면 첫 출력.
    Guid ReadShownOutput(Guid current) const noexcept;
    // 노드 메뉴와 핀 메뉴에 머티리얼 편집기의 항목을 더한다(ReleaseNodeViewing이 캔버스에서 뗀다).
    void ExtendGraphMenu(const GraphContextMenuContext& context,
                         ui::MenuBuilder& menu) const noexcept;
    // 그래프 정리 도구와 노드 명령을 시작한다(MaterialEditorWindowGraphTools.cpp — outputType_을
    // 정한 뒤).
    Result<void> BuildGraphTools(const MaterialEditorWindowArgs& args) noexcept;
    // 캔버스와 모델에서 도구를 뗀다. 명령이 약하게 잡으므로 객체는 남긴다.
    void ReleaseGraphTools() noexcept;
    // node를 뷰포트와 그래프에 보인다(0이면 머티리얼로 돌아간다).
    bool ShowNode(Guid node, const Text& banner) noexcept;
    // Update의 노드 보기 부분이다. 볼 수 있는 창일 때만 제목에 눈 단추를 둔다.
    void UpdateNodeViewing() noexcept;
    // 끄거나 상자를 치는 중이 아니라 그래프를 읽어도 되는지다.
    bool CanReadGraph() const noexcept;
    // 부르는 함수가 바뀐 호출 노드의 핀을 맞추고 알린다(MaterialEditorWindowCallPins.cpp).
    Result<void> BuildCallPins(const MaterialEditorWindowArgs& args) noexcept;
    void UpdateCallPins() noexcept;
    bool CallPinsNeedFrames() const noexcept;
    // 지금 진단해도 되는지다(끄는 중이거나 놓은 창이면 거짓).
    bool CanDiagnose() const noexcept;
    // Update가 그래프를 다시 진단할지다. Live Update가 꺼져 있으면 처음 한 번과 볼
    // 노드를 바꾼 때만 한다.
    bool WantsDiagnosis() const noexcept;
    // 마지막 진단 뒤 문서나 의존 에셋이 바뀌었는지다.
    bool IsDiagnosisStale() const noexcept;
    // 번역하지 않고 셰이더 오류나 노드 제목만 다시 읽을 것이 있는지다.
    bool HasNewDiagnosisText() const noexcept;
    // 진단 결과로 목록과 노드 표지를 바꾼다. 새 오류가 있으면 Stats 탭을 앞에 세운다.
    void ShowDiagnosis(const Result<MaterialDiagnosisChange>& changed) noexcept;
    void RevealStats() noexcept;
    // 지금 상태를 적용한 상태로 붙잡는다(MaterialEditorWindowApply.cpp).
    Result<void> BuildApply(const MaterialEditorWindowArgs& args) noexcept;
    // 편집한 수 기본값을 레벨에 보인다(15.9절 MED116).
    Result<void> BuildDraftValues(const MaterialEditorWindowArgs& args) noexcept;
    bool DraftValuesNeedFrames() const noexcept;
    void UpdateDraftValues() noexcept;
    void ReleaseDraftValues() noexcept;
    // 바뀐 그래프를 지금 진단하고 앞의 오류 몇 개를 준다. 오류: 진단하지 못함.
    Result<void> ReadApplyErrors(MaterialApplyErrors& out) noexcept;
    // 에셋의 논리 경로다. 오류: 색인과 패키지에 없음 NotFound, 할당 실패.
    Result<void> ReadAssetPath(String& out) const noexcept;
    // 물음에 쓰는 에셋 이름이다. 오류: ReadAssetPath와 같다.
    Result<void> ReadAssetName(String& out) const noexcept;
    // Update의 진단 부분이다.
    void RefreshDiagnosis() noexcept;
    // 그래프 위의 이동 줄을 만들고 그래프 탭의 내용을 짠다(BuildDocks 앞 —
    // MaterialEditorWindowTitleBar.cpp).
    Result<void> BuildTitleBar(const MaterialEditorWindowArgs& args) noexcept;
    void UpdateTitleBar() noexcept;
    void ReleaseTitleBar() noexcept;
    Result<void> BuildDocks(const MaterialEditorWindowArgs& args) noexcept;
    // Preview Scene Settings 탭을 등록한다(MaterialEditorWindowPreviewScene.cpp). 뷰포트 모듈이
    // 없으면 아무것도 하지 않는다.
    Result<void> RegisterPreviewScene(const MaterialEditorWindowArgs& args,
                                      ui::DockManager& area) noexcept;
    Result<void> BuildCommands(const MaterialEditorWindowArgs& args) noexcept;
    // 붙일 조각을 고치게 하고, 함수 창이면 자기를 다시 부르는 호출을 막는다
    // (MaterialEditorWindowCallGuard.cpp — nodeAssets_와 캔버스를 만든 뒤).
    Result<void> BuildCallGuard(const MaterialEditorWindowArgs& args) noexcept;
    // Asset Browser의 에셋을 캔버스에 놓게 한다(MaterialEditorWindowDrop.cpp — BuildCallGuard 뒤).
    Result<void> BuildDrop(const MaterialEditorWindowArgs& args) noexcept;
    void ReleaseDrop() noexcept;
    // 다른 종류의 그래프에서 복사한 조각을 이 그래프의 것으로 바꾸고, 붙일 수 없는 노드를 뺀다.
    void PreparePaste(nodegraph::GraphFragment& fragment) noexcept;
    // 호출을 거절했으면 한 번 알린다. 알렸으면 참이다.
    bool NotifyRefusedCall() noexcept;
    // 그래프가 자기를 다시 부르면 적용하지 않을 까닭이다. 오류: 그래프를 읽지 못함, 할당 실패.
    Result<Optional<Text>> ReadCallRefusal() noexcept;
    // 고른 노드를 Details에 잇는다(MaterialEditorWindowDetails.cpp — 결과 노드 종류를 정한 뒤).
    Result<void> BuildNodeDetails(const MaterialEditorWindowArgs& args) noexcept;
    // 노드 속성을 문서에 쓰기 전에 이름이 같은 파라미터 노드와 에셋이 정하는 속성을
    // 맞춘다(Details와 Parameters 탭의 처리기 — MED71). 오류: 맞추기의 오류(그 편집은 쓰지 않는다).
    Result<void> AdjustNodeEdit(GraphNodePropertyChange& change) noexcept;
    // 거절된 노드 편집을 window(에셋 창 — 없으면 null)에 알린다.
    void NotifyNodeEditRejected(AssetEditorWindow* window, const CommandResult& result) noexcept;
    // Parameters 탭의 내용을 짓는다(MaterialEditorWindowParameters.cpp). 세부 공장이 대상을 바꾸지
    // 못하면 Warning을 남기고 탭 없이 연다.
    Result<void> BuildParameters(const MaterialEditorWindowArgs& args) noexcept;
    Result<void> RegisterParameters(const SharedPtr<ui::TextShaper>& shaper,
                                    ui::DockManager& area) noexcept;
    void ReleaseParameters() noexcept;
    bool IsShowingParameters() const noexcept;
    // Custom Primitive Data 탭의 표를 짓는다(MaterialEditorWindowPrimitiveData.cpp).
    Result<void> BuildPrimitiveData(const MaterialEditorWindowArgs& args) noexcept;
    Result<void> RegisterPrimitiveData(const SharedPtr<ui::TextShaper>& shaper,
                                       ui::DockManager& area) noexcept;
    void ReleasePrimitiveData() noexcept;
    bool IsShowingPrimitiveData() const noexcept;
    // Layer Parameters 탭을 짓는다(MaterialEditorWindowLayers.cpp). 함수 창에는 없다. 번역 재료나
    // 대상을 바꾸는 세부 공장이 없으면 Warning을 남기고 탭 없이 연다.
    Result<void> BuildLayers(const MaterialEditorWindowArgs& args) noexcept;
    Result<void> RegisterLayers(const SharedPtr<ui::TextShaper>& shaper,
                                ui::DockManager& area) noexcept;
    void ReleaseLayers() noexcept;
    bool IsShowingLayers() const noexcept;
    // Nodes Overview 탭의 표를 짓는다(MaterialEditorWindowOverview.cpp).
    Result<void> BuildOverview(const MaterialEditorWindowArgs& args) noexcept;
    Result<void> RegisterOverview(const SharedPtr<ui::TextShaper>& shaper,
                                  ui::DockManager& area) noexcept;
    void ReleaseOverview() noexcept;
    bool IsShowingOverview() const noexcept;
    // Named Reroutes 탭의 목록을 짓는다(MaterialEditorWindowReroutes.cpp).
    Result<void> BuildReroutes(const MaterialEditorWindowArgs& args) noexcept;
    Result<void> RegisterReroutes(const SharedPtr<ui::TextShaper>& shaper,
                                  ui::DockManager& area) noexcept;
    void ReleaseReroutes() noexcept;
    bool IsShowingReroutes() const noexcept;
    // HLSL Code 탭의 내용을 짓는다(MaterialEditorWindowCode.cpp). Stats의 진단을 쓴다.
    Result<void> BuildCode(const MaterialEditorWindowArgs& args) noexcept;
    Result<void> RegisterCode(const SharedPtr<ui::TextShaper>& shaper,
                              ui::DockManager& area) noexcept;
    void ReleaseCode() noexcept;
    bool IsShowingCode() const noexcept;
    void UpdateCode() noexcept;
    bool CodeNeedsFrames() const noexcept;
    // Platform Stats를 짓는다(MaterialEditorWindowPlatformStats.cpp). 진단 뒤에
    // 짓는다.
    Result<void> BuildPlatformStats(const MaterialEditorWindowArgs& args) noexcept;
    // 형식마다의 번역을 다시 할 때가 될 때마다 달라지는 수다. 다시 진단했거나 오류에 쓰는 에셋의
    // 이름이 바뀐 때다. 0은 아직 진단하지 않았다.
    uint64 TranslationRevision() const noexcept;
    void UpdatePlatformStats() noexcept;
    bool PlatformStatsNeedFrames() const noexcept;
    // 필요하면 그래프를 진단하거나 셰이더 오류를 다시 고른다.
    void UpdateDiagnosis() noexcept;
    // ShowNodeInDetails로 보인 노드가 사라졌으면 선택으로 돌아간다.
    void DropMissingDetailsNode() noexcept;
    // 선택 통지와 예약을 끊는다.
    void StopDetails() noexcept;
    // 클립보드 self-check다(ME1c2b2 — 5.10절). 실패는 Error 로그와 거짓이다.
    bool SelfCheckClipboard() noexcept;
    // 읽기 전용 self-check다(MaterialEditor 5.7절 ME1b4 세부 6): 그래프 모델이 읽기 전용이고,
    // 전체를 골라도 Copy만 켜져 복사되며 Cut·Paste·Delete·Duplicate·Auto Arrange는 꺼지고 노드 수는
    // 그대로다. 실패는 Error 로그와 거짓이다.
    bool SelfCheckReadOnly() noexcept;
    // 노드 메뉴 self-check다(MaterialEditor 5.8절 ME1e 세부 5): 빈 곳 메뉴로 Constant를 더하면
    // 노드가 하나 늘고 그 노드가 골라지며 undo 하나로 되돌아가고, 결과 노드 첫 입력(Base Color)에서
    // 연 메뉴로 Constant3을 더하면 새 노드가 그 입력에 이어지고 undo 하나로 되돌아간다. 실패는
    // Error 로그와 거짓이다.
    bool SelfCheckNodeMenu() noexcept;
    // 보기 가운데에서 offset(패널 거리)만큼 떨어진 곳에 연 노드 메뉴로 이름이 name인 항목을 더한다
    // (pins는 메뉴를 연 핀 — 오른쪽 클릭·핀 끌기와 같은 길).
    bool AddNodeFromMenu(Span<const GraphPinRef> pins, StringView name, Vec2 offset = {}) noexcept;
    // 하나만 고른 노드의 속성 바이트를 out에 읽는다(self-check용 — 못 읽으면 거짓).
    bool ReadSelectedNode(Array<uint8>& out) const noexcept;
    // 하나만 고른 노드의 속성 바이트가 bytes인지다.
    bool SelectedNodeIs(Span<const uint8> bytes) const noexcept;
    // Palette self-check다(MaterialEditor 9.4절): 옆줄 서랍을 열어 목록을 보고, 검색해 고른
    // Multiply를 그래프의 빈 곳에 끌어 놓으면 노드가 하나 늘고 undo 하나로 사라진다. 읽기 전용
    // 문서면 놓을 수 없음을 본다. 실패는 Error 로그와 거짓이다.
    bool SelfCheckPalette(const PanelSelfCheckContext& context) noexcept;
    // 에셋을 빈 곳과 노드에 놓고 되돌린다(MaterialEditorWindowDrop.cpp — 읽기 전용이면 하지
    // 않는다).
    bool SelfCheckAssetDrop(const PanelSelfCheckContext& context) noexcept;
    // 찾기 self-check다(MaterialEditor 10.4절): Search 명령이 탭을 열어 검색 칸에 초점을 주고, 찾은
    // 핀에서 그 노드로 가며, 맞는 것이 없으면 그렇게 알린다. 끝나면 탭을 닫는다. 프레임을 그릴 수
    // 없으면 하지 않는다. 실패는 Error 로그와 거짓이다.
    bool SelfCheckFind(const PanelSelfCheckContext& context) noexcept;
    // Stats self-check다(MaterialEditor 11.5절): 정상 그래프의 자원 수가 보이고, 입력이 빠진 노드를
    // 이으면 오류 줄과 노드 표지가 생기며 줄을 열면 그 노드로 간다. undo 하나로 사라진다. 프레임을
    // 그릴 수 없으면 하지 않는다. 실패는 Error 로그와 거짓이다.
    bool SelfCheckStats(const PanelSelfCheckContext& context) noexcept;
    // 결과 노드의 쓰이는 입력 input에 입력이 빠진 노드를 이어 오류 줄과 표지를 본다.
    bool SelfCheckMissingInput(const PanelSelfCheckContext& context,
                               const GraphPinRef& input) noexcept;
    // input에 이은 Custom 노드의 틀린 HLSL이 그 노드의 오류로 나오고 되돌리면 사라지는지 본다.
    bool SelfCheckShaderErrors(const PanelSelfCheckContext& context,
                               const GraphPinRef& input) noexcept;
    // HLSL Code self-check다(MaterialEditor 14.4절): 탭을 열면 번역한 코드가 보인다. 끝나면 닫는다.
    bool SelfCheckCode(const PanelSelfCheckContext& context) noexcept;
    // 열린 HLSL Code 탭의 콤보로 다른 형식과 품질을 고르면 그 코드가 보이는지 본다. 끝나면
    // 되돌린다(MaterialEditor 14.6a절).
    bool SelfCheckPlatformCode(const PanelSelfCheckContext& context) noexcept;
    // 셰이더 오류가 있을 때 Stats 행의 메뉴가 코드의 그 줄로 가는지 본다. 끝나면 닫는다.
    bool SelfCheckCodeError(const PanelSelfCheckContext& context) noexcept;
    // Platform Stats self-check다(MaterialEditor 14.6절): 명령으로 열면 고른 열이 모두 채워지고,
    // Settings 메뉴가 열린다. 끝나면 닫고 고른 것을 되돌린다.
    bool SelfCheckPlatformStats(const PanelSelfCheckContext& context) noexcept;
    // 셰이더 오류가 있을 때 표 위에 알리는지 본다. 끝나면 닫는다.
    bool SelfCheckPlatformErrors(const PanelSelfCheckContext& context) noexcept;
    // Preview Scene Settings self-check다(MaterialEditor 12.5a절): 탭이 닫혀 있고, 툴바의 프로필
    // 메뉴가 여는 길로 Details와 같은 묶음에 열리며, 설정을 고칠 수 있다. 끝나면 닫는다. 실패는
    // Error 로그와 거짓이다.
    bool SelfCheckPreviewScene(const PanelSelfCheckContext& context) noexcept;
    // 적용 self-check다(MaterialEditor 12.4절): 그래프를 바꾸면 Apply가 켜지고 되돌려 적용하면
    // 꺼지며, Live Update를 끄면 진단이 멈춘다. 그래프는 처음과 같아진다. 프레임을 그릴 수 없으면
    // 하지 않는다. 실패는 Error 로그와 거짓이다.
    bool SelfCheckApply(const PanelSelfCheckContext& context) noexcept;
    // 노드 속성 self-check다(MaterialEditor 7.5절 ME2b·ME2d): 새 Constant3을 고르면 Details가 그
    // 속성이고, 색 바꾸기와 기준값 되돌리기가 undo 하나씩이며, 끄는 동안 노드가 따라 바뀌고
    // 취소하면 돌아온다. 결과 노드가 든 선택과 빈 선택은 머티리얼이고 섞인 선택은 설명만 함께
    // 갖는다. 그래프는 처음과 같아진다. 실패는 Error 로그와 거짓이다.
    bool SelfCheckNodeDetails(const PanelSelfCheckContext& context) noexcept;
    // 핀을 만드는 배열 원소의 self-check다(MaterialEditor 7.7절): Details에서 지형 grass 출력의
    // 원소를 더하면 원소마다 다른 핀이 생기고 undo 하나씩 되돌아간다. 그래프는 처음과 같아진다.
    // 실패는 Error 로그와 거짓이다.
    bool SelfCheckPinElements(const PanelSelfCheckContext& context) noexcept;
    // Usage self-check다(MaterialEditor 7.6절): 사용 대상 하나를 켜면 undo 하나로 되돌아가고,
    // UserInterface 머티리얼은 Static Mesh만 보인다. 머티리얼은 처음과 같아진다. 프레임을 그릴 수
    // 없으면 하지 않는다. 실패는 Error 로그와 거짓이다.
    bool SelfCheckUsages(const PanelSelfCheckContext& context) noexcept;
    // 결과 노드 핀 self-check다(MaterialEditor 8.4절): 결과 노드가 규칙이 정한 핀만 보이고,
    // Surface를 잇거나 Use Material Attributes를 켜면 핀이 바뀌며 undo 하나로 되돌아간다. 프레임을
    // 그릴 수 없으면 하지 않는다. 실패는 Error 로그와 거짓이다.
    bool SelfCheckOutputPins(const PanelSelfCheckContext& context) noexcept;
    // 노드 그림 self-check다(MaterialEditor 12.5b절): 더한 노드에 결과가 보이고, 입력이 빠진 노드는
    // 경고이며, 실시간과 모두 다시 만들기 명령이 그림을 다시 만든다. 그래프는 처음과 같아진다. 노드
    // 그림이 없거나 프레임을 그릴 수 없으면 하지 않는다. 실패는 Error 로그와 거짓이다.
    bool SelfCheckNodePreviews(const PanelSelfCheckContext& context) noexcept;
    // Texture Coordinate 노드 node의 그림 위에 커서를 두고 값 툴팁을 본다(12.5b절 ME6d4 세부).
    bool SelfCheckNodeValue(const PanelSelfCheckContext& context, Guid node) noexcept;
    // 노드 보기 self-check다(MaterialEditor 12.5b절 ME6d3): 더한 노드를 보이면 미리보기 그림이
    // 바뀌고 멈추면 돌아온다. 보는 노드를 지우면 멈춘다. 그래프는 처음과 같아진다. 읽기 전용이거나
    // 프레임을 그릴 수 없으면 하지 않는다. 실패는 Error 로그와 거짓이다.
    bool SelfCheckNodeViewing(const PanelSelfCheckContext& context) noexcept;
    // 평면 화면 self-check다(MaterialEditor 12.5c절): 도메인을 User Interface로 바꾸면 평면 화면이
    // 보이고, 되돌리면 3D 화면으로 돌아온다. 그래프와 설정은 처음과 같아진다. 읽기 전용이거나
    // 프레임을 그릴 수 없으면 하지 않는다. 실패는 Error 로그와 거짓이다.
    bool SelfCheckFlatPreview(const PanelSelfCheckContext& context) noexcept;
    // 그래프 정리 self-check다(MaterialEditor 13.3절): Hide Unrelated가 이어지지 않은 노드를 흐리게
    // 하고, Clean Up이 쓰이지 않는 노드를 지우며 undo 하나로 돌아온다. 툴바 메뉴와 핀 숨기기를
    // 캡처한다. 그래프와 설정은 처음과 같아진다. 읽기 전용이거나 프레임을 그릴 수 없으면 하지
    // 않는다. 실패는 Error 로그와 거짓이다.
    bool SelfCheckGraphTools(const PanelSelfCheckContext& context) noexcept;
    // 함수 창 self-check다(MaterialEditor 15.10절 ME9d2, MaterialEditorWindowFunctionCheck.cpp):
    // Home이 출력으로 가고, 출력에 이은 값이 미리보기에 보이고, 입력을 지울 때 묻고, 레이어의
    // 출력은 지울 수 없다. 창과 물음을 캡처하고 되돌린다. 읽기 전용이거나 프레임을 그릴 수 없으면
    // 하지 않는다. 실패는 Error 로그와 거짓이다.
    bool SelfCheckFunction(const PanelSelfCheckContext& context) noexcept;
    // 고른 함수 입력을 지울 때 물음에 No와 Yes로 답해 보고 되돌린다.
    bool SelfCheckDeleteQuestion(const PanelSelfCheckContext& context) noexcept;
    bool SelfCheckLayerOutput(Guid output) noexcept;
    // Preview State self-check다(MaterialEditor 14.3절 ME8a): Quality Switch의 두 입력에 이은
    // 노드가 품질에 따라 흐려진다. 그래프와 메뉴를 캡처하고 되돌린다. 읽기 전용이거나 프레임을 그릴
    // 수 없으면 하지 않는다. 실패는 Error 로그와 거짓이다.
    bool SelfCheckPreviewState(const PanelSelfCheckContext& context) noexcept;
    // 창의 맨 위 Element다(host 툴바는 창 내용 밖에 있다).
    ui::Element& WindowRoot() const noexcept;
    // 노드 메뉴와 핀 메뉴의 명령, 두 번 눌러 여는 색 선택기다(MaterialEditorWindowNodeActions.cpp).
    bool SelfCheckNodeActions(const PanelSelfCheckContext& context) noexcept;
    // Operator와 Convert의 단추로 핀을 더하고 메뉴를 연 뒤 되돌린다(15.9절).
    bool SelfCheckNodeControls(const PanelSelfCheckContext& context) noexcept;
    // Parameters·Nodes Overview self-check다(MaterialEditor 13.5절 ME7c): 파라미터 노드를 더하면
    // Parameters 탭에 줄이 생기고 Overview가 텍스처를 센다. 묶음 이름 목록까지 캡처하고 undo 하나로
    // 되돌린다. 읽기 전용이거나 프레임을 그릴 수 없으면 하지 않는다. 실패는 Error 로그와 거짓이다.
    bool SelfCheckParameterTabs(const PanelSelfCheckContext& context) noexcept;
    // 부르는 함수 안의 파라미터 self-check다(MaterialEditorWindowCalledCheck.cpp). 파라미터가 있는
    // 함수를 만들어 그래프에 놓고 Parameters 탭을 캡처한 뒤 되돌린다. 에셋을 만들므로 버려도 되는
    // 프로젝트에서만 한다. 실패는 Error 로그와 거짓이다.
    bool SelfCheckCalledParameters(const PanelSelfCheckContext& context) noexcept;
    // Named Reroutes self-check다(MaterialEditor 13.6절 ME7d2): 새 선언이 저마다 다른 이름으로
    // 목록에 서고, 끌어 놓으면 같은 색의 사용 노드가 생긴다. 목록과 메뉴를 캡처하고 되돌린다. 읽기
    // 전용이거나 프레임을 그릴 수 없으면 하지 않는다. 실패는 Error 로그와 거짓이다.
    bool SelfCheckReroutes(const PanelSelfCheckContext& context) noexcept;
    // Custom Primitive Data self-check다(MaterialEditor 13.6절 ME7d3a): 파라미터의 번호가 목록에
    // 서고, 겹친 번호를 알리고, 켰을 때만 미리보기 메시에 들어가고, 그 값이 그림에 나온다(Renderer
    // 58.9절 CPD7). 목록과 메뉴와 그림을 캡처하고 되돌린다. 읽기 전용이거나 프레임을 그릴 수 없으면
    // 하지 않는다. 실패는 Error 로그와 거짓이다.
    bool SelfCheckPrimitiveData(const PanelSelfCheckContext& context) noexcept;
    // 검사할 파라미터들을 더한다. shown은 그림으로 볼 Vector 노드의 id다.
    bool AddPrimitiveDataNodes(Guid& shown) noexcept;
    bool SelfCheckPrimitivePicture(const PanelSelfCheckContext& context, Guid node) noexcept;
    // Layer Parameters self-check다(15.8절 "머티리얼 창"): 새 레이어 노드에 배경이 있고, 탭이
    // 레이어를 노드에 쓰고, undo를 따라간다. 레이어 둘의 화면을 캡처하고 되돌린다. 읽기 전용이거나
    // 프레임을 그릴 수 없으면 하지 않는다. 실패는 Error 로그와 거짓이다.
    bool SelfCheckLayers(const PanelSelfCheckContext& context) noexcept;
    // 미리보기 메시가 가진 custom primitive data의 수다.
    usize PreviewPrimitiveDataCount() const noexcept;
    // self-check의 파라미터 노드를 undo 하나로 더하고 그 id를 added에 담는다.
    bool AddParameterNodes(Array<Guid>& added) noexcept;
    // self-check가 머티리얼의 field를 편집 명령으로 바꾼다(undo 하나). field가 없으면 Failed다.
    CommandResult WriteMaterialField(StringView field, const FieldValue& value) noexcept;
    // 그래프에서 아무것도 없는 자리다(창 좌표, 없으면 빈 Optional).
    Optional<Vec2> EmptyGraphPoint() const noexcept;
    // 결과 노드에 있는 핀이 규칙이 보이라고 한 핀과 같은지다.
    bool ResultPinsFollowRules(Guid result) const noexcept;
    // 결과 노드의 첫 입력 핀이다(없거나 읽지 못하면 빈 Optional).
    Optional<GraphPinRef> ResultFirstInput() const noexcept;
    // 보이는 그래프에서 node의 첫 입력 핀이다(없거나 읽지 못하면 빈 Optional).
    Optional<GraphPinRef> FirstInputOf(Guid node) const noexcept;
    // 지금 그래프에 from 노드 → to 핀 간선이 있는지다.
    bool HasEdge(Guid from, const GraphPinRef& to) const noexcept;
    // 지금 문서의 노드 수와 결과 노드 수다(모델이 없거나 읽지 못하면 false).
    bool CountNodes(usize& nodes, usize& results) const noexcept;
    // 결과 노드가 아닌 첫 노드다(문서 순서 — 없으면 0 Guid).
    Guid FirstOrdinaryNode() const noexcept;
    bool HasModel() const noexcept;
    // 지금 그래프 배치의 노드 자리를 문서 순서대로 담는다(Auto Arrange 전후 비교 — 모델이 없거나
    // 읽지 못하면 false).
    bool LayoutPositions(Array<Vec2>& positions) const noexcept;

    Allocator& allocator_;
    // 노드 정의다(Build 뒤 — 모듈의 것이라 이 창보다 오래 산다).
    const material::MaterialNodeCatalog* nodeCatalog_ = nullptr;
    // 번역 재료다(없을 수 있다 — self-check가 함수를 만든다).
    const MaterialCookCatalog* cookCatalog_ = nullptr;
    // Details의 Usage 줄이다(7.6절 MED121 — details_가 빌리므로 그보다 나중에 놓는다).
    SharedPtr<MaterialUsageLayout> usages_;
    InspectorInstanceLayout detailsLayouts_[1]{};
    AssetDetailsContent details_{};
    SharedPtr<GraphSessionModel> model_;
    SharedPtr<GraphCanvas> canvas_;
    // 그래프 사이의 이동과 그래프 위의 줄이다(줄이 이동을 빌린다 — Release가 먼저 뗀다).
    GraphNavigator navigator_;
    SharedPtr<GraphTitleBar> titleBar_;
    // 그래프 탭의 내용이다(이동 줄과 캔버스).
    SharedPtr<ui::Element> graphContent_;
    // 이동 줄에 이름을 쓴 때의 에셋 색인 번호다.
    uint64 titleRevision_ = 0;
    bool titleNamed_ = false;
    // 머티리얼 설정에 따라 결과 노드 핀을 숨기고 흐리게 한다(8장 — Release가 캔버스에서 뗀다).
    SharedPtr<MaterialPinPresenter> pins_;
    // 노드 제목의 에셋 이름이다(캔버스·진단·노드 보기가 함께 쓴다).
    SharedPtr<MaterialAssetTitles> titles_;
    // 새 노드와 Details 편집에 에셋이 정하는 속성을 채운다(9.2절 MEN7 — Release가 캔버스와 대리
    // 편집에서 뗀 뒤 부순다).
    UniquePtr<MaterialNodeAssets> nodeAssets_;
    // 고치는 함수를 다시 부르게 될 함수를 가린다(함수 창만 — nodeAssets_와 함께 놓는다).
    UniquePtr<MaterialCallGuard> callGuard_;
    // 캔버스에 놓은 에셋을 받는다(nodeAssets_와 callGuard_를 쓴다 — 둘보다 먼저 멈춘다).
    UniquePtr<MaterialAssetDropTarget> drop_;
    // self-check가 끌기 표시를 만드는 글자 배치기다.
    SharedPtr<ui::TextShaper> dropShaper_;
    // 함수 호출 노드의 핀을 함수에 맞춘다(15.1절 MED110 — nodeAssets_를 쓴다).
    UniquePtr<MaterialCallPins> callPins_;
    // 이 창의 서비스다(알림 — 창 내용보다 오래 산다. 시험이면 null일 수 있다).
    AssetEditorWindow* hostWindow_ = nullptr;
    // Palette와 노드 메뉴의 항목을 댄다(9.2절 — Release가 캔버스를 놓기 전에 멈춘다).
    UniquePtr<MaterialPaletteFeed> paletteFeed_;
    // 찾기 화면이 쓰는 머티리얼 검색 글이다(nodeAssets_를 쓴다 — Release가 화면에서 뗀 뒤 부순다).
    UniquePtr<MaterialFindWords> findWords_;
    SharedPtr<GraphFindResults> find_;
    MaterialSubjectKind subjectKind_ = MaterialSubjectKind::Material;
    // 함수를 번역할 임시 머티리얼이다(머티리얼 창이면 null). 진단과 노드 그림이 빌린다.
    UniquePtr<MaterialFunctionStandIn> standIn_;
    // Stats 탭이다. 목록은 진단의 글을 빌리므로 진단보다 먼저 부순다.
    UniquePtr<MaterialDiagnosis> diagnosis_;
    UniquePtr<MaterialStatsListing> stats_;
    SharedPtr<MessageLogListView> statsView_;
    // HLSL Code 탭이다(diagnosis_를 빌린다 — Release가 진단을 놓기 전에 멈춘다).
    SharedPtr<MaterialCodeTab> code_;
    // 탭에서 고른 형식의 코드다(code_가 빌린다 — ReleaseCode가 탭을 먼저 멈춘다).
    UniquePtr<MaterialPlatformCode> platformCode_;
    // Platform Stats다. diagnosis_가 놓이기 전에 멈춘다.
    UniquePtr<MaterialPlatformStatsPanel> platformStats_;
    // 마지막으로 진단한 문서 revision이다(0은 아직 하지 않았다).
    uint64 diagnosedRevision_ = 0;
    // 그래프를 다시 진단한 횟수다. Platform Stats가 따라간다.
    uint64 diagnosisCount_ = 0;
    // 마지막 진단이 성공했는지다.
    bool diagnosed_ = false;
    // 노드 그림이다(Release가 캔버스에서 뗀 뒤 멈춘다).
    SharedPtr<MaterialNodePreviews> nodePreviews_;
    // 뷰포트로 보는 노드다(Release가 모델을 놓기 전에 멈춘다).
    SharedPtr<MaterialNodeViewing> viewing_;
    // 그래프 정리 도구다(nodeAssets_를 쓴다 — Release가 모델을 놓기 전에 멈춘다).
    SharedPtr<MaterialGraphTools> tools_;
    // 고른 노드와 핀에 하는 명령이다(nodeAssets_를 쓴다 — tools_와 함께 멈춘다).
    SharedPtr<MaterialNodeActions> actions_;
    // 함수의 입출력을 지울 때 묻는다(함수 창만).
    UniquePtr<MaterialFunctionDeleteQuestion> deleteQuestion_;
    SharedPtr<MaterialNodeOpener> opener_;
    // 노드 제목에 눈 단추를 두었는지다.
    bool offersNodeViewing_ = false;
    // 미리보기가 빌린다(Release가 미리보기를 놓은 뒤 멈춘다).
    SharedPtr<MaterialApplyFlow> apply_;
    UniquePtr<MaterialDraftValues> draftValues_;
    SharedPtr<MaterialPreview> preview_;
    // 미리보기 장면을 빌린다(Release가 미리보기보다 먼저 놓는다).
    SharedPtr<PreviewSceneTab> previewScene_;
    SharedPtr<ui::DockManager> docks_;
    // Details가 고른 노드를 따라가게 한다(세부 내용이 놓은 뒤 부순다).
    UniquePtr<GraphDetails> nodeDetails_;
    // 파라미터 노드의 묶음 이름 제안이다(두 대리 편집이 빌린다 — 뒤에 부순다).
    UniquePtr<MaterialParameterGroups> parameterGroups_;
    // Parameters 탭이다(nodeAssets_를 쓴다 — Release가 모델을 놓기 전에 멈춘다).
    SharedPtr<MaterialParametersTab> parameters_;
    // Custom Primitive Data 탭이다(nodeAssets_와 미리보기를 쓴다 — Release가 둘을 놓기 전에
    // 멈춘다).
    UniquePtr<MaterialPrimitiveDataTab> primitiveData_;
    // Layer Parameters 탭이다(Release가 모델과 머티리얼을 놓기 전에 멈춘다).
    UniquePtr<MaterialLayersTab> layers_;
    // Nodes Overview 탭이다(nodeAssets_를 쓴다 — Release가 모델을 놓기 전에 멈춘다).
    UniquePtr<MaterialOverviewTab> overview_;
    // Named Reroutes 탭이다(Release가 모델을 놓기 전에 멈춘다).
    UniquePtr<MaterialRerouteTab> reroutes_;
    // ShowNodeInDetails로 보인 노드가 있는지 마지막으로 본 문서 판이다.
    uint64 detailsNodeRevision_ = 0;
    // 창 명령 목록이다(캔버스를 약하게 잡는다 — 이 창보다 오래 산다,
    // MakeMaterialEditorCommandList).
    SharedPtr<ui::CommandList> commands_;
    // 캔버스 클립보드의 조각 JSON 문맥이다(ME1c2b 세부 6 — Release가 캔버스에서 뗀 뒤 놓는다).
    SharedPtr<nodegraph::GraphTextContext> clipboardText_;
    // 그래프 세션의 에셋이다(결과 노드 없음 Warning의 경로를 찾는다).
    AssetId asset_{};
    // 클립보드 출처 에셋 id다(asset_의 값 — self-check가 본다).
    Guid clipboardAsset_{};
    // 머티리얼 문서와 그 명령이다(self-check가 설정을 바꾼다 — Release가 놓는다).
    EditDocument* document_ = nullptr;
    EditCommands* edits_ = nullptr;
    EditorAssetSession* assets_ = nullptr;
    ObjectHandle material_{};
    // 결과 노드 종류 이름이다(BuildCommands가 찾는다).
    Name outputType_{};
    bool released_ = false;
};

} // namespace rocks::editor
