#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "MaterialEditorWindow.h"

#include <EditorFramework/Commands/GenericCommandIds.h>
#include <EditorFramework/MessageLog/MessageLogListView.h>
#include <EditorFramework/Panels/PanelIcons.h>
#include <EditorFramework/Shell/ShellAppliedEdits.h>
#include <EditorFramework/Shell/ShellExtensions.h>
#include <EditorMaterial/MaterialEditorIds.h>

#include "Apply/MaterialApplyFlow.h"
#include "Apply/MaterialDraftValues.h"
#include "Code/MaterialCodeTab.h"
#include "EditorMaterialLog.h"
#include "Functions/MaterialCallGuard.h"
#include "Functions/MaterialFunctionDeleteQuestion.h"
#include "Functions/MaterialFunctionStandIn.h"
#include "GraphTools/MaterialAssetDropTarget.h"
#include "GraphTools/MaterialConvertEntries.h"
#include "GraphTools/MaterialInnerPins.h"
#include "GraphTools/MaterialNodeControls.h"
#include "GraphTools/MaterialGraphTools.h"
#include "GraphTools/MaterialNodeActions.h"
#include "GraphTools/MaterialNodeOpener.h"
#include "GraphTools/MaterialReroutes.h"
#include "MaterialCallPins.h"
#include "MaterialDiagnosis.h"
#include "MaterialEditorCommands.h"
#include "MaterialFindWords.h"
#include "MaterialGraphBinding.h"
#include "MaterialNodeAssets.h"
#include "MaterialPalette.h"
#include "MaterialPaletteFeed.h"
#include "MaterialPinPresenter.h"
#include "MaterialStatsListing.h"
#include "MaterialUsageLayout.h"
#include "NodePreviews/MaterialNodePreviews.h"
#include "NodePreviews/MaterialNodeViewing.h"
#include "NodeTitles/MaterialAssetTitles.h"
#include "Overview/MaterialOverviewTab.h"
#include "Parameters/MaterialParameterGroups.h"
#include "Parameters/MaterialParametersTab.h"
#include "PlatformStats/MaterialPlatformCode.h"
#include "PlatformStats/MaterialPlatformStatsPanel.h"
#include "Preview/MaterialFlatServices.h"
#include "Preview/MaterialPreview.h"
#include "Layers/MaterialLayersTab.h"
#include "PrimitiveData/MaterialPrimitiveDataTab.h"
#include "Reroutes/MaterialRerouteTab.h"

#include <AssetDatabase/AssetIndex.h>
#include <AssetDatabase/AssetService.h>
#include <AssetDatabase/EditorPackageSet.h>
#include <Core/Containers/Array.h>
#include <Core/Delegate.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Text/NamePool.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>
#include <EditorBackend/AssetEditing/AssetDocument.h>
#include <EditorBackend/AssetEditing/EditorAssetSession.h>
#include <EditorBackend/GraphEditing/GraphBinding.h>
#include <EditorBackend/GraphEditing/GraphEditing.h>
#include <EditorBackend/GraphEditing/GraphNodeEditing.h>
#include <EditorViewport/EditorPreviewViewport.h>
#include <EditorViewport/PreviewSceneTab.h>
#include <GraphView/GraphActionMenu.h>
#include <GraphView/GraphCanvas.h>
#include <GraphView/GraphDetails.h>
#include <GraphView/GraphEditorCommandIds.h>
#include <GraphView/GraphFindResults.h>
#include <GraphView/GraphSessionModel.h>
#include <GraphView/GraphTitleBar.h>
#include <GraphView/GraphVisualRegistry.h>
#include <Localization/Loc.h>
#include <Material/Material.generated.h>
#include <Material/Material.h>
#include <Material/MaterialFunction.generated.h>
#include <Material/MaterialFunction.h>
#include <Object/NativeClass.h>
#include <MaterialSchema/MaterialGraphTypes.h>
#include <NodeGraph/GraphDocument.h>
#include <NodeGraph/NodeTypeRegistry.h>
#include <NodeGraphTools/GraphText.h>
#include <Object/ObjectRegistry.h>
#include <ToolElements/Docking/DockManager.h>
#include <ToolElements/Docking/DockTabSpawners.h>
#include <UiCore/Styles/FontStyle.h>
#include <UiFramework/Application/Commands.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiFramework/Text/TextLabel.h>

namespace rocks::editor {

namespace {

// 기본 배치다(5.8절 — 왼쪽 기둥 0.25, 그 안 위·아래 1:1, UE v17 두 stack에 계수가 없다 — 1.1절).
// UE는 0.2지만 우리 기본 창 폭에서는 Details 이름이 두세 글자만 남아 SoundGraph와 같은 폭으로 둔다.
constexpr float MaterialEditorLeftColumnShare = 0.25f;
constexpr float MaterialEditorDetailsShare = 0.5f;
// Palette 서랍의 처음 폭이다. UE는 0.14지만 우리 기본 창 폭에서는 노드 이름이 잘려 조금 넓힌다.
constexpr float MaterialEditorPaletteShare = 0.2f;
// Stats와 Find Results 탭이 Graph 아래에서 차지하는 몫이다(UE 0.2).
constexpr float MaterialEditorBottomShare = 0.2f;
// self-test Home 검사의 보기 가운데 허용 차이다(그래프 단위 — 배율 단계 반올림).
constexpr float MaterialEditorSelfCheckTolerance = 1.0f;
// 노드 메뉴 self-check가 고르는 항목 이름이다(속성 struct가 있는 상수 종류 — ME1e 세부 5).
constexpr StringView MaterialEditorSelfCheckConstant = "Constant";
constexpr StringView MaterialEditorSelfCheckConstant3 = "Constant3";

constexpr TextLiteral MaterialEditorViewportText = Loc("MaterialEditor.Tab.Viewport", "Viewport");
constexpr TextLiteral MaterialEditorDetailsText = Loc("MaterialEditor.Tab.Details", "Details");
constexpr TextLiteral MaterialEditorGraphText = Loc("MaterialEditor.Tab.Graph", "Graph");
constexpr TextLiteral MaterialEditorPaletteText = Loc("MaterialEditor.Tab.Palette", "Palette");
constexpr TextLiteral MaterialEditorFindResultsText =
    Loc("MaterialEditor.Tab.FindResults", "Find Results");
constexpr TextLiteral MaterialEditorStatsTabText = Loc("MaterialEditor.Tab.Stats", "Stats");

// self-check 메모리 클립보드 대역이다(ME1c2b2 — OS 클립보드를 건드리지 않는다). SelfCheck가
// 도는 동안만 그 지역 글을 가리킨다(소유 스레드 전용 — 그 밖에서는 null이라 읽기·쓰기가
// NotReady다).
String* MaterialEditorSelfCheckClipboard = nullptr;

Result<void> MaterialEditorSelfCheckClipboardRead(String& output) noexcept {
    if (MaterialEditorSelfCheckClipboard == nullptr) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    return output.TryAppend(MaterialEditorSelfCheckClipboard->View());
}

Result<void> MaterialEditorSelfCheckClipboardWrite(StringView text) noexcept {
    if (MaterialEditorSelfCheckClipboard == nullptr) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    MaterialEditorSelfCheckClipboard->Clear();
    return MaterialEditorSelfCheckClipboard->TryAppend(text);
}

// self-check 실패를 Error 로그로 남기고 조건을 돌려준다.
bool MaterialEditorSelfExpect(bool condition, StringView what, bool& passed) noexcept {
    if (!condition) {
        Log::Error(LogEditorMaterial, "Material editor self check failed: {Check}", what);
        passed = false;
    }

    return condition;
}

// 두 배치가 같은 순서의 같은 자리인지 본다(Auto Arrange 전후·undo 뒤 비교 — 노드마다 비교하므로
// 자리를 서로 바꾸는 배치도 다르다고 본다).
bool SameMaterialEditorLayout(const Array<Vec2>& left, const Array<Vec2>& right) noexcept {
    if (left.Size() != right.Size()) {
        return false;
    }

    for (usize index = 0; index < left.Size(); ++index) {
        if (!(left[index] == right[index])) {
            return false;
        }
    }

    return true;
}

} // namespace

MaterialEditorWindow::MaterialEditorWindow(Allocator& allocator) noexcept
    : allocator_(allocator), navigator_(allocator) {
}

MaterialEditorWindow::~MaterialEditorWindow() noexcept {
    Release();
}

Result<void> MaterialEditorWindow::Build(const MaterialEditorWindowArgs& args) noexcept {
    if (args.editor == nullptr || !args.commandSet || args.extensions == nullptr ||
        args.registry == nullptr || args.nodes == nullptr || args.catalog == nullptr ||
        !args.visuals || args.preferences == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const AssetEditorArgs& editor = *args.editor;
    // 그래프 기반이 없으면 열지 않는다(MED12 — host가 Error와 오류 대화상자). 셸 명령 셋(Generic·
    // GraphEditor)이 없으면 편집 단축키(undo·Delete 등)가 빠지므로 역시 열지 않는다(조용한 대체
    // 금지).
    if (editor.graphs == nullptr || editor.graphCommands == nullptr || args.generic == nullptr ||
        args.graphEditor == nullptr) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    if (editor.bindings == nullptr || editor.details.document == nullptr ||
        editor.details.commands == nullptr || editor.details.object.IsNull() ||
        !editor.details.shaper || editor.details.assets == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // Details는 셸 세부 공장(Inspector)이 만든다 — 대상은 머티리얼 객체다(MED6).
    auto usages = SharedPtr<MaterialUsageLayout>::TryMake(
        allocator_, *editor.details.document, *editor.details.commands, editor.details.object);
    if (!usages) {
        return Result<void>::Failure(usages.Error());
    }

    usages_ = Move(usages.Value());
    detailsLayouts_[0] = {.type = ObjectTypeIdOf<Material>(),
                          .customize = Delegate<Result<void>(InspectorLayoutBuilder&)>::CreateRaw(
                              usages_.Get(), &MaterialUsageLayout::Build)};
    AssetDetailsArgs detailsArgs = editor.details;
    detailsArgs.instanceLayouts = detailsLayouts_;
    auto details = args.extensions->MakeAssetDetails(detailsArgs);
    if (!details) {
        return Result<void>::Failure(details.Error());
    }

    details_ = Move(details.Value());
    Result<void> built = BuildGraph(args);
    if (built) {
        built = BuildCallPins(args);
    }

    if (built) {
        built = BuildPalette(args);
    }

    if (built) {
        built = BuildFind(args);
    }

    if (built) {
        built = BuildStats(args);
    }

    if (built) {
        built = BuildCode(args);
    }

    // 함수에는 플랫폼마다 만드는 셰이더가 없다(15.6절 "창" 2항).
    if (built && !IsFunctionWindow()) {
        built = BuildPlatformStats(args);
    }

    if (built) {
        built = BuildApply(args);
    }

    if (built) {
        built = BuildDraftValues(args);
    }

    if (built) {
        built = BuildNodePreviews(args);
    }

    if (built) {
        built = BuildParameters(args);
    }

    if (built) {
        built = BuildPrimitiveData(args);
    }

    if (built) {
        built = BuildLayers(args);
    }

    if (built) {
        built = BuildOverview(args);
    }

    if (built) {
        built = BuildReroutes(args);
    }

    if (built) {
        built = BuildTitleBar(args);
    }

    if (built) {
        built = BuildDocks(args);
    }

    if (built) {
        built = BuildNodeViewing(args);
    }

    if (built) {
        built = BuildCommands(args);
    }

    if (built) {
        built = BuildNodeDetails(args);
    }

    if (!built) {
        Release();
        return built;
    }

    // 결과 노드가 없는 그래프도 연다(MED12 — Home은 원점으로 간다). 한 번 Warning이다.
    // 출력이 없는 함수는 Stats가 알린다.
    usize nodes = 0;
    usize results = 0;
    if (!IsFunctionWindow() && CountNodes(nodes, results) && results == 0) {
        auto entry = editor.details.assets->Service().Index().FindById(asset_);
        if (entry) {
            Log::Warning(LogEditorMaterial, "The material {Asset} has no result node",
                         entry.Value()->path.View());
        } else {
            Log::Warning(LogEditorMaterial, "The material {Asset} has no result node", asset_);
        }
    }

    return Result<void>::Success();
}

Result<void> MaterialEditorWindow::ReadSubjectKind(EditorPackageSet& packages,
                                                   ObjectHandle object) noexcept {
    // 그래프 세션이 객체를 열기 전에 빌림을 놓는다.
    const auto subject = MaterialSubject::Read(packages.Registry(), packages.Access(), object);
    if (!subject) {
        return Result<void>::Failure(subject.Error());
    }

    subjectKind_ = subject.Value().Kind();
    return Result<void>::Success();
}

Result<void> MaterialEditorWindow::BuildGraph(const MaterialEditorWindowArgs& args) noexcept {
    const AssetEditorArgs& editor = *args.editor;
    EditorPackageSet& packages = editor.details.assets->Packages();
    if (auto read = ReadSubjectKind(packages, editor.details.object); !read) {
        return read;
    }

    const GraphBinding binding = IsFunctionWindow()
                                     ? MakeMaterialFunctionGraphBinding(*args.registry)
                                     : MakeMaterialGraphBinding(*args.registry);
    if (!binding.IsValid()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const DocumentId document = editor.details.document->Id();
    auto session = editor.graphs->Open(document, editor.details.object, binding);
    if (!session) {
        return Result<void>::Failure(session.Error());
    }

    auto model =
        GraphSessionModel::TryMake(allocator_, *editor.graphs, *session.Value(),
                                   *editor.graphCommands, *editor.details.commands, document);
    if (!model) {
        return Result<void>::Failure(model.Error());
    }

    auto canvas = SharedPtr<GraphCanvas>::TryMake(allocator_, allocator_, editor.details.shaper);
    if (!canvas) {
        return Result<void>::Failure(canvas.Error());
    }

    // 머티리얼 그래프 색(UE 제목색 규칙·흰 핀과 연결선 — ME1c2b 세부 1–3)은 모델보다 먼저 단다.
    canvas.Value()->SetVisuals(args.visuals);
    if (auto modeled = canvas.Value()->SetModel(model.Value()); !modeled) {
        return modeled;
    }

    // 캔버스 편집 단축키(Generic·GraphEditor 셋 — Build가 둘 다 있음을 확인했다).
    if (auto bound = canvas.Value()->SetCommands(args.generic, args.graphEditor, editor.bindings);
        !bound) {
        (void)canvas.Value()->SetModel({});
        return bound;
    }

    // 클립보드 조각 문맥이다(ME1c2b 세부 6 — 에셋 Registry의 Name pool·Registry·접근 문맥, OS
    // 클립보드). 그래프 세션 Open이 같은 Name pool을 요구하므로 catalog와 같은 pool이다.
    NamePool* names = packages.Registry().Names();
    if (names == nullptr) {
        (void)canvas.Value()->SetModel({});
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    auto text = SharedPtr<nodegraph::GraphTextContext>::TryMake(
        allocator_, allocator_, *names, packages.Registry(), packages.Access());
    if (!text) {
        (void)canvas.Value()->SetModel({});
        return Result<void>::Failure(text.Error());
    }

    asset_ = session.Value()->GetAssetId();
    if (IsFunctionWindow()) {
        auto standIn = UniquePtr<MaterialFunctionStandIn>::TryMake(
            allocator_, MaterialFunctionStandIn::Sources{.packages = packages,
                                                         .catalog = *args.catalog,
                                                         .function = editor.details.object,
                                                         .asset = asset_,
                                                         .applied = editor.appliedEdits});
        if (!standIn) {
            (void)canvas.Value()->SetModel({});
            return Result<void>::Failure(standIn.Error());
        }

        standIn_ = Move(standIn.Value());
    }

    clipboardAsset_ = asset_.value;
    canvas.Value()->SetClipboard({.text = text.Value().Get(), .sourceAsset = clipboardAsset_});
    clipboardText_ = Move(text.Value());

    auto pins = SharedPtr<MaterialPinPresenter>::TryMake(allocator_, allocator_);
    if (!pins) {
        (void)canvas.Value()->SetModel({});
        return Result<void>::Failure(pins.Error());
    }

    auto titles = SharedPtr<MaterialAssetTitles>::TryMake(
        allocator_, allocator_,
        MaterialAssetTitles::Sources{.index = editor.details.assets->Service().Index(),
                                     .packages = packages,
                                     .catalog = *args.nodes,
                                     .material = asset_});
    if (!titles) {
        (void)canvas.Value()->SetModel({});
        return Result<void>::Failure(titles.Error());
    }

    titles_ = Move(titles.Value());
    pins.Value()->SetNodeCatalog(*args.nodes);
    pins.Value()->SetAssetTitles(titles_);
    Result<void> started = pins.Value()->Initialize(args.registry->Names());
    if (started) {
        started =
            pins.Value()->Start(*editor.details.document, editor.details.object, canvas.Value());
    }

    if (!started) {
        (void)canvas.Value()->SetModel({});
        return started;
    }

    nodeCatalog_ = args.nodes;
    auto nodeAssets = UniquePtr<MaterialNodeAssets>::TryMake(
        allocator_, allocator_,
        MaterialNodeAssets::Sources{.packages = packages,
                                    .index = editor.details.assets->Service().Index(),
                                    .browsing = editor.details.browsing,
                                    .catalog = *args.nodes,
                                    .applied = editor.appliedEdits,
                                    .edited = asset_});
    if (!nodeAssets) {
        pins.Value()->Stop();
        (void)canvas.Value()->SetModel({});
        return Result<void>::Failure(nodeAssets.Error());
    }

    nodeAssets_ = Move(nodeAssets.Value());
    if (auto followed =
            pins.Value()->SetFunctionSources({.assets = *nodeAssets_,
                                              .packages = packages,
                                              .index = editor.details.assets->Service().Index(),
                                              .catalog = *args.nodes,
                                              .registry = *args.registry,
                                              .applied = editor.appliedEdits});
        !followed) {
        pins.Value()->Stop();
        (void)canvas.Value()->SetModel({});
        return followed;
    }

    // 새 노드에 항목의 재경유 선언이나 Convert의 핀, 함수, Asset Browser에서 고른 에셋을 넣는다.
    canvas.Value()->SetNodePrepare(nodegraph::GraphNodePrepare::CreateLambda(
        [this](const nodegraph::GraphNodePrepareArgs& prepare, Array<uint8>& properties) noexcept {
            Result<bool> filled = Result<bool>::Success(false);
            {
                auto read = model_->Read();
                filled = read ? FillNewRerouteUsage(read.Value().View(), allocator_, *nodeCatalog_,
                                                    prepare, properties)
                              : Result<bool>::Failure(read.Error());
            }

            if (filled && !filled.Value()) {
                filled = FillNewConvert(allocator_, *nodeCatalog_, prepare, properties);
            }

            if (!filled || filled.Value()) {
                return filled ? Result<void>::Success() : Result<void>::Failure(filled.Error());
            }

            Result<void> assigned = nodeAssets_->FillNew(prepare, properties);
            if (!assigned && !prepare.checking) {
                (void)NotifyRefusedCall();
            }

            return assigned;
        }));

    pins_ = Move(pins.Value());
    document_ = editor.details.document;
    edits_ = editor.details.commands;
    assets_ = editor.details.assets;
    material_ = editor.details.object;
    canvas.Value()->SetPinPresenter(SharedPtr<GraphPinPresenter>(pins_));
    auto controls = SharedPtr<MaterialNodeControls>::TryMake(allocator_, allocator_, *nodeCatalog_,
                                                             WeakPtr<GraphCanvas>(canvas.Value()));
    if (!controls) {
        return Result<void>::Failure(controls.Error());
    }

    canvas.Value()->SetNodeControls(SharedPtr<GraphNodeControls>(controls.Value()));
    auto innerPins = SharedPtr<MaterialInnerPins>::TryMake(allocator_, allocator_, *nodeCatalog_,
                                                           WeakPtr<GraphCanvas>(canvas.Value()));
    if (!innerPins) {
        return Result<void>::Failure(innerPins.Error());
    }

    canvas.Value()->SetNodeInnerPins(SharedPtr<GraphNodeInnerPins>(innerPins.Value()));
    model_ = Move(model.Value());
    canvas_ = Move(canvas.Value());
    const Result<void> guarded = BuildCallGuard(args);
    return guarded ? BuildDrop(args) : Result<void>::Failure(guarded.Error());
}

MaterialPalette* MaterialEditorWindow::Palette() const noexcept {
    return paletteFeed_ ? paletteFeed_->Palette().Get() : nullptr;
}

Result<void> MaterialEditorWindow::BuildPalette(const MaterialEditorWindowArgs& args) noexcept {
    auto feed = UniquePtr<MaterialPaletteFeed>::TryMake(allocator_, allocator_);
    if (!feed) {
        return Result<void>::Failure(feed.Error());
    }

    paletteFeed_ = Move(feed.Value());
    return paletteFeed_->Start({.registry = *args.registry,
                                .nodes = *args.nodes,
                                .index = args.editor->details.assets->Service().Index(),
                                .events = args.editor->assetEvents,
                                .nodeCommands = args.nodeCommands,
                                .bindings = args.bindings,
                                .favorites = args.favorites,
                                .editedFunction = IsFunctionWindow() ? asset_ : AssetId{}},
                               *canvas_, args.editor->details.shaper);
}

Result<void> MaterialEditorWindow::BuildDocks(const MaterialEditorWindowArgs& args) noexcept {
    const SharedPtr<ui::TextShaper>& shaper = args.editor->details.shaper;
    auto docks = SharedPtr<ui::DockManager>::TryMake(allocator_, allocator_);
    auto preview = SharedPtr<MaterialPreview>::TryMake(allocator_, allocator_);
    if (!docks || !preview) {
        return Result<void>::Failure(!docks ? docks.Error() : preview.Error());
    }

    auto flat = MakeShellFlatServices(allocator_, args.editor->preview, args.openSettings, asset_);
    if (!flat) {
        return Result<void>::Failure(flat.Error());
    }

    if (auto built = preview.Value()->Build(
            *args.editor, *args.preferences,
            {.applying = apply_.Get(), .viewports = args.viewports, .flat = Move(flat.Value())});
        !built) {
        return built;
    }

    preview_ = Move(preview.Value());
    ui::DockManager& area = *docks.Value();
    area.SetTextShaper(shaper);
    auto viewportSpawner = ui::MakeDockTabSpawner(allocator_, shaper, MaterialEditorViewportText,
                                                  SharedPtr<ui::Element>(preview_->Viewport()));
    auto detailsSpawner = ui::MakeDockTabSpawner(allocator_, shaper, MaterialEditorDetailsText,
                                                 details_.element, details_.lease);
    auto graphSpawner = ui::MakeDockTabSpawner(allocator_, shaper, MaterialEditorGraphText,
                                               SharedPtr<ui::Element>(graphContent_));
    auto paletteSpawner = ui::MakeDockTabSpawner(allocator_, shaper, MaterialEditorPaletteText,
                                                 SharedPtr<ui::Element>(paletteFeed_->Palette()));
    auto findSpawner = ui::MakeDockTabSpawner(allocator_, shaper, MaterialEditorFindResultsText,
                                              SharedPtr<ui::Element>(find_));
    auto statsSpawner = ui::MakeDockTabSpawner(allocator_, shaper, MaterialEditorStatsTabText,
                                               SharedPtr<ui::Element>(statsView_));
    if (!viewportSpawner || !detailsSpawner || !graphSpawner || !paletteSpawner || !findSpawner ||
        !statsSpawner) {
        return Result<void>::Failure(!viewportSpawner  ? viewportSpawner.Error()
                                     : !detailsSpawner ? detailsSpawner.Error()
                                     : !graphSpawner   ? graphSpawner.Error()
                                     : !paletteSpawner ? paletteSpawner.Error()
                                     : !findSpawner    ? findSpawner.Error()
                                                       : statsSpawner.Error());
    }

    Result<void> ready =
        area.RegisterSpawner(MaterialEditorViewportTab, Text(MaterialEditorViewportText), {},
                             ui::DockRole::Panel, true, true, Move(viewportSpawner.Value()));
    if (ready) {
        ready = area.RegisterSpawner(MaterialEditorDetailsTab, Text(MaterialEditorDetailsText), {},
                                     ui::DockRole::Panel, true, true, Move(detailsSpawner.Value()));
    }

    if (ready) {
        ready = area.RegisterSpawner(MaterialEditorGraphTab, Text(MaterialEditorGraphText), {},
                                     ui::DockRole::Panel, true, true, Move(graphSpawner.Value()));
    }

    if (ready) {
        ready = area.RegisterSpawner(MaterialEditorPaletteTab, Text(MaterialEditorPaletteText), {},
                                     ui::DockRole::Panel, true, true, Move(paletteSpawner.Value()));
    }

    if (ready) {
        ready =
            area.RegisterSpawner(MaterialEditorFindResultsTab, Text(MaterialEditorFindResultsText),
                                 {}, ui::DockRole::Panel, true, true, Move(findSpawner.Value()));
    }

    if (ready) {
        ready = area.RegisterSpawner(MaterialEditorStatsTab, Text(MaterialEditorStatsTabText), {},
                                     ui::DockRole::Panel, true, true, Move(statsSpawner.Value()));
    }

    if (ready) {
        ready = area.SetTabIcon(MaterialEditorStatsTab, panel_icons::Stats);
    }

    if (ready) {
        ready = area.SetTabIcon(MaterialEditorViewportTab, panel_icons::Viewport);
    }

    if (ready) {
        ready = area.SetTabIcon(MaterialEditorDetailsTab, panel_icons::Details);
    }

    if (ready) {
        ready = area.SetTabIcon(MaterialEditorGraphTab, panel_icons::Graph);
    }

    if (ready) {
        ready = area.SetTabIcon(MaterialEditorPaletteTab, panel_icons::Palette);
    }

    if (ready) {
        ready = area.SetTabIcon(MaterialEditorFindResultsTab, panel_icons::FindResults);
    }

    if (ready) {
        ready = RegisterCode(shaper, area);
    }

    if (ready && platformStats_) {
        // 창의 docks_는 배치가 끝나야 찬다.
        ready = platformStats_->Register(docks.Value(), MaterialEditorPlatformStatsTab);
    }

    if (ready) {
        ready = RegisterPreviewScene(args, area);
    }

    if (ready) {
        ready = RegisterParameters(shaper, area);
    }

    if (ready) {
        ready = RegisterPrimitiveData(shaper, area);
    }

    if (ready) {
        ready = RegisterLayers(shaper, area);
    }

    if (ready) {
        ready = RegisterOverview(shaper, area);
    }

    if (ready) {
        ready = RegisterReroutes(shaper, area);
    }

    // 기본 배치: 가운데 Graph, 왼쪽 기둥(위 Viewport·아래 Details), 오른쪽 옆줄에 접은 Palette와
    // Named Reroutes, Graph 아래 Stats, Viewport·Graph 탭 줄 숨김(UE). Stats와 Find Results는 같은
    // 자리를 선언해 한 묶음이 된다. 닫아 둔 HLSL Code와 Platform Stats도 그 묶음이다. Parameters,
    // Nodes Overview, 닫아 둔 Preview Scene Settings와 Custom Primitive Data와 Layer Parameters는
    // Details와 같은 묶음이다(UE).
    if (ready) {
        ready = area.OpenTab(MaterialEditorGraphTab);
    }

    if (ready) {
        ready = area.DockAtEdge(MaterialEditorViewportTab, ui::DockSide::Left,
                                MaterialEditorLeftColumnShare);
    }

    if (ready) {
        ready = area.Dock(MaterialEditorDetailsTab, MaterialEditorViewportTab, ui::DockSide::Bottom,
                          MaterialEditorDetailsShare);
    }

    if (ready) {
        ready = area.DockAtEdge(MaterialEditorPaletteTab, ui::DockSide::Right,
                                MaterialEditorPaletteShare);
    }

    if (ready) {
        ready = area.DockToSidebar(MaterialEditorPaletteTab);
    }

    if (ready) {
        ready = area.DockAtEdge(MaterialEditorNamedReroutesTab, ui::DockSide::Right,
                                MaterialEditorPaletteShare);
    }

    if (ready) {
        ready = area.DockToSidebar(MaterialEditorNamedReroutesTab);
    }

    if (ready) {
        ready = area.SetClosedPlace(MaterialEditorStatsTab, MaterialEditorGraphTab,
                                    ui::DockSide::Bottom, MaterialEditorBottomShare);
    }

    if (ready) {
        ready = area.OpenTab(MaterialEditorStatsTab);
    }

    if (ready) {
        ready = area.SetClosedPlace(MaterialEditorFindResultsTab, MaterialEditorGraphTab,
                                    ui::DockSide::Bottom, MaterialEditorBottomShare);
    }

    if (ready) {
        ready = area.SetClosedPlace(MaterialEditorHlslCodeTab, MaterialEditorGraphTab,
                                    ui::DockSide::Bottom, MaterialEditorBottomShare);
    }

    if (ready && platformStats_) {
        ready = area.SetClosedPlace(MaterialEditorPlatformStatsTab, MaterialEditorGraphTab,
                                    ui::DockSide::Bottom, MaterialEditorBottomShare);
    }

    if (ready && previewScene_) {
        ready = area.SetClosedPlace(MaterialEditorPreviewSceneTab, MaterialEditorDetailsTab,
                                    ui::DockSide::Center);
    }

    if (ready && parameters_) {
        ready = area.SetClosedPlace(MaterialEditorParametersTab, MaterialEditorDetailsTab,
                                    ui::DockSide::Center);
        if (ready) {
            ready = area.OpenTab(MaterialEditorParametersTab);
        }
    }

    if (ready) {
        ready = area.SetClosedPlace(MaterialEditorCustomPrimitiveDataTab, MaterialEditorDetailsTab,
                                    ui::DockSide::Center);
    }

    if (ready && layers_) {
        ready = area.SetClosedPlace(MaterialEditorLayersTab, MaterialEditorDetailsTab,
                                    ui::DockSide::Center);
    }

    if (ready) {
        ready = area.SetClosedPlace(MaterialEditorOverviewTab, MaterialEditorDetailsTab,
                                    ui::DockSide::Center);
    }

    if (ready) {
        ready = area.OpenTab(MaterialEditorOverviewTab);
    }

    // Details가 앞에 선다(UE SetForegroundTab).
    if (ready) {
        ready = area.ActivateTab(MaterialEditorDetailsTab);
    }

    if (ready) {
        ready = area.SetHideTabWell(MaterialEditorViewportTab, true);
    }

    if (ready) {
        ready = area.SetHideTabWell(MaterialEditorGraphTab, true);
    }

    if (!ready) {
        return ready;
    }

    docks_ = Move(docks.Value());
    code_->SetDocks(docks_);
    if (previewScene_) {
        ConnectPreviewSceneTab(*preview_->Viewport(), docks_, MaterialEditorPreviewSceneTab);
    }

    return Result<void>::Success();
}

Result<void> MaterialEditorWindow::BuildCommands(const MaterialEditorWindowArgs& args) noexcept {
    // 결과 노드 종류 이름이다(catalog Initialize가 등록하며 intern했다 — 없으면 등록부 이상이므로
    // 열지 않는다, 조용한 대체 금지).
    auto output = args.registry->Names().TryFind(material::MaterialOutputNodeTypeName);
    if (!output) {
        Log::Error(LogEditorMaterial,
                   "The material node registry has no {Type} node type; the material editor "
                   "does not open",
                   material::MaterialOutputNodeTypeName);
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    outputType_ = output.Value();
    if (auto started = BuildGraphTools(args); !started) {
        return started;
    }

    auto commands =
        MakeMaterialEditorCommandList(allocator_, args.commandSet, *args.editor->bindings,
                                      {.canvas = WeakPtr<GraphCanvas>(canvas_),
                                       .docks = WeakPtr<ui::DockManager>(docks_),
                                       .find = WeakPtr<GraphFindResults>(find_),
                                       .apply = WeakPtr<MaterialApplyFlow>(apply_),
                                       .previews = WeakPtr<MaterialNodePreviews>(nodePreviews_),
                                       .viewing = WeakPtr<MaterialNodeViewing>(viewing_),
                                       .tools = WeakPtr<MaterialGraphTools>(tools_),
                                       .actions = WeakPtr<MaterialNodeActions>(actions_)},
                                      outputType_);
    if (!commands) {
        return Result<void>::Failure(commands.Error());
    }

    commands_ = Move(commands.Value());
    return Result<void>::Success();
}

SharedPtr<ui::CommandList> MaterialEditorWindow::ElementCommands() const noexcept {
    return canvas_ ? canvas_->GraphEditorCommandList() : SharedPtr<ui::CommandList>();
}

bool MaterialEditorWindow::HasModel() const noexcept {
    return canvas_ && canvas_->Model();
}

bool MaterialEditorWindow::LayoutPositions(Array<Vec2>& positions) const noexcept {
    positions.Clear();
    if (!HasModel()) {
        return false;
    }

    auto read = canvas_->Model()->Read();
    if (!read) {
        return false;
    }

    for (const nodegraph::GraphLayout& graph : read.Value().Layout().graphs) {
        for (const nodegraph::NodeLayout& node : graph.nodes) {
            if (!positions.TryPushBack(node.position)) {
                return false;
            }
        }
    }

    return true;
}

bool MaterialEditorWindow::CountNodes(usize& nodes, usize& results) const noexcept {
    nodes = 0;
    results = 0;
    if (!HasModel()) {
        return false;
    }

    auto read = canvas_->Model()->Read();
    if (!read) {
        return false;
    }

    // 캔버스 Copy·SelectAll과 같은 범위(보이는 graph 하나)만 센다.
    const Guid shown = canvas_->Graph();
    for (const nodegraph::Graph& graph : read.Value().Document().graphs) {
        if (!(graph.id == shown)) {
            continue;
        }

        for (const nodegraph::GraphNode& node : graph.nodes) {
            ++nodes;
            if (node.type == outputType_) {
                ++results;
            }
        }

        return true;
    }

    return false;
}

Guid MaterialEditorWindow::FirstOrdinaryNode() const noexcept {
    if (!HasModel()) {
        return Guid{};
    }

    auto read = canvas_->Model()->Read();
    if (!read) {
        return Guid{};
    }

    const Guid shown = canvas_->Graph();
    for (const nodegraph::Graph& graph : read.Value().Document().graphs) {
        if (!(graph.id == shown)) {
            continue;
        }

        for (const nodegraph::GraphNode& node : graph.nodes) {
            if (node.type != outputType_) {
                return node.id;
            }
        }
    }

    return Guid{};
}

bool MaterialEditorWindow::SelfCheckClipboard() noexcept {
    bool passed = true;
    const GraphCanvasClipboard original = canvas_->Clipboard();
    const ui::CommandList* generic = canvas_->Commands();
    if (!MaterialEditorSelfExpect(
            generic != nullptr && clipboardText_ && original.text == clipboardText_.Get() &&
                original.sourceAsset == clipboardAsset_ && !(clipboardAsset_ == Guid{}),
            "the material graph canvas has the window clipboard context", passed)) {
        return false;
    }

    // 메모리 대역으로 바꾼다(문맥·출처는 그대로 — 끝나면 원래 클립보드로 되돌린다).
    String buffer(allocator_);
    MaterialEditorSelfCheckClipboard = &buffer;
    GraphCanvasClipboard memory = original;
    memory.platform.readClipboardText = &MaterialEditorSelfCheckClipboardRead;
    memory.platform.writeClipboardText = &MaterialEditorSelfCheckClipboardWrite;
    canvas_->SetClipboard(memory);
    // Ctrl+C·Ctrl+V와 같은 캔버스 명령이다.
    const auto copyPaste = [generic]() noexcept {
        return generic->IsEnabled(GenericCopyCommand) && generic->Execute(GenericCopyCommand) &&
               generic->IsEnabled(GenericPasteCommand) && generic->Execute(GenericPasteCommand);
    };

    usize nodes = 0;
    usize results = 0;
    const bool counted = CountNodes(nodes, results);
    const usize before = nodes;
    const Guid single = FirstOrdinaryNode();
    // 전제가 어긋나면 이어 가지 않는다(undo가 이 검사와 무관한 앞 편집을 되돌리지 않게).
    if (MaterialEditorSelfExpect(counted && before > 1 && results == 1 && !(single == Guid{}),
                                 "the material graph has a result node and other nodes", passed)) {
        // 결과 노드가 아닌 노드 하나: 하나 늘고 붙인 노드 하나만 골라지며 undo 하나로 되돌아간다.
        const Guid selected[] = {single};
        canvas_->SetSelection(selected);
        const bool pastedOne = copyPaste() && CountNodes(nodes, results) && nodes == before + 1;
        MaterialEditorSelfExpect(pastedOne && results == 1 && canvas_->Selection().Count() == 1 &&
                                     !canvas_->IsSelected(single),
                                 "Copy and Paste add one selected copy of a material node", passed);
        if (pastedOne) {
            MaterialEditorSelfExpect(canvas_->UndoEdit() && CountNodes(nodes, results) &&
                                         nodes == before && results == 1,
                                     "one undo removes the pasted material node", passed);
        }

        // 결과 노드를 포함한 전부: 결과 노드만 빠져 (전체 - 1)만큼 늘고 undo 하나로 되돌아간다.
        canvas_->SelectAll();
        const bool pastedAll = copyPaste() && CountNodes(nodes, results) && nodes > before;
        MaterialEditorSelfExpect(pastedAll && nodes == before * 2 - 1 && results == 1,
                                 "Copy and Paste of the whole material graph leave the result "
                                 "node out",
                                 passed);
        if (pastedAll) {
            MaterialEditorSelfExpect(canvas_->UndoEdit() && CountNodes(nodes, results) &&
                                         nodes == before && results == 1,
                                     "one undo removes the pasted material graph", passed);
        }
    }

    canvas_->ClearSelection();
    canvas_->SetClipboard(original);
    MaterialEditorSelfCheckClipboard = nullptr;
    return passed;
}

Optional<GraphPinRef> MaterialEditorWindow::ResultFirstInput() const noexcept {
    if (!HasModel()) {
        return {};
    }

    Guid result{};
    {
        auto read = canvas_->Model()->Read();
        if (!read) {
            return {};
        }

        const Guid shown = canvas_->Graph();
        for (const nodegraph::Graph& graph : read.Value().Document().graphs) {
            if (!(graph.id == shown)) {
                continue;
            }

            for (const nodegraph::GraphNode& node : graph.nodes) {
                if (node.type == outputType_) {
                    result = node.id;
                    break;
                }
            }
        }
    }

    return result == Guid{} ? Optional<GraphPinRef>() : FirstInputOf(result);
}

Optional<GraphPinRef> MaterialEditorWindow::FirstInputOf(Guid wanted) const noexcept {
    if (!HasModel()) {
        return {};
    }

    auto read = canvas_->Model()->Read();
    if (!read) {
        return {};
    }

    const nodegraph::GraphReadView view = read.Value().View();
    const Guid shown = canvas_->Graph();
    for (const nodegraph::Graph& graph : read.Value().Document().graphs) {
        if (!(graph.id == shown)) {
            continue;
        }

        for (const nodegraph::GraphNode& node : graph.nodes) {
            if (!(node.id == wanted)) {
                continue;
            }

            nodegraph::PinList pins(allocator_);
            if (!view.CollectPins(graph, node, pins)) {
                return {};
            }

            for (const nodegraph::PinDescriptor& pin : pins.View()) {
                if (pin.direction == nodegraph::PinDirection::Input) {
                    return GraphPinRef{node.id, pin.key, nodegraph::PinDirection::Input};
                }
            }
        }
    }

    return {};
}

bool MaterialEditorWindow::HasEdge(Guid from, const GraphPinRef& to) const noexcept {
    if (!HasModel()) {
        return false;
    }

    auto read = canvas_->Model()->Read();
    if (!read) {
        return false;
    }

    const Guid shown = canvas_->Graph();
    for (const nodegraph::Graph& graph : read.Value().Document().graphs) {
        if (!(graph.id == shown)) {
            continue;
        }

        for (const nodegraph::GraphEdge& edge : graph.edges) {
            if (edge.fromNode == from && edge.toNode == to.node && edge.toPin == to.pin) {
                return true;
            }
        }
    }

    return false;
}

bool MaterialEditorWindow::AddNodeFromMenu(Span<const GraphPinRef> pins, StringView name,
                                           Vec2 offset) noexcept {
    const Vec2 point = canvas_->View().PanelToGraph(canvas_->GetGeometry().size * 0.5f + offset);
    if (!canvas_->OpenActionMenu(point, pins)) {
        return false;
    }

    GraphActionMenu* menu = canvas_->OpenedActionMenu();
    if (menu == nullptr) {
        canvas_->CloseActionMenu();
        return false;
    }

    for (usize index = 0; index < menu->EntryCount(); ++index) {
        if (menu->EntryAt(index).displayName == name) {
            return menu->ChooseEntry(index);
        }
    }

    canvas_->CloseActionMenu();
    return false;
}

bool MaterialEditorWindow::SelfCheckNodeMenu() noexcept {
    bool passed = true;
    usize nodes = 0;
    usize results = 0;
    if (!MaterialEditorSelfExpect(CountNodes(nodes, results),
                                  "the material graph can be read for the node menu check",
                                  passed)) {
        return false;
    }

    const usize before = nodes;
    const auto chosenNode = [this]() noexcept {
        const OrderedSet<Guid>& selection = canvas_->Selection();
        return selection.Count() == 1 ? *selection.begin() : Guid{};
    };

    // 빈 곳 메뉴: Constant(속성 있는 종류)가 하나 늘고 골라진다.
    canvas_->ClearSelection();
    const bool added = AddNodeFromMenu({}, MaterialEditorSelfCheckConstant) &&
                       CountNodes(nodes, results) && nodes == before + 1;
    MaterialEditorSelfExpect(added && !(chosenNode() == Guid{}) && !canvas_->ActionMenuOpen(),
                             "the node menu adds one selected Constant node", passed);
    if (added) {
        MaterialEditorSelfExpect(canvas_->UndoEdit() && CountNodes(nodes, results) &&
                                     nodes == before,
                                 "one undo removes the Constant node", passed);
    }

    // 결과 노드 첫 입력에서 연 메뉴: Constant3이 그 입력에 이어진다.
    const Optional<GraphPinRef> input = ResultFirstInput();
    if (MaterialEditorSelfExpect(input.HasValue(), "the result node has an input pin", passed)) {
        const GraphPinRef pins[] = {*input};
        canvas_->ClearSelection();
        const bool wired = AddNodeFromMenu(pins, MaterialEditorSelfCheckConstant3) &&
                           CountNodes(nodes, results) && nodes == before + 1;
        const Guid created = chosenNode();
        MaterialEditorSelfExpect(wired && !(created == Guid{}) && HasEdge(created, *input),
                                 "the node menu from the result input wires a new Constant3",
                                 passed);
        if (wired) {
            MaterialEditorSelfExpect(canvas_->UndoEdit() && CountNodes(nodes, results) &&
                                         nodes == before,
                                     "one undo removes the wired Constant3 node", passed);
        }
    }

    canvas_->ClearSelection();
    return passed;
}

bool MaterialEditorWindow::SelfCheckReadOnly() noexcept {
    bool passed = true;
    const GraphCanvasClipboard original = canvas_->Clipboard();
    const ui::CommandList* generic = canvas_->Commands();
    const SharedPtr<ui::CommandList> element = ElementCommands();
    usize nodes = 0;
    usize results = 0;
    if (!MaterialEditorSelfExpect(
            generic != nullptr && element && CountNodes(nodes, results) && nodes > 1,
            "the read-only material graph has nodes and command lists", passed)) {
        return false;
    }

    // 메모리 대역으로 바꾼다(Copy가 OS 클립보드를 건드리지 않게 — 끝나면 되돌린다).
    String buffer(allocator_);
    MaterialEditorSelfCheckClipboard = &buffer;
    GraphCanvasClipboard memory = original;
    memory.platform.readClipboardText = &MaterialEditorSelfCheckClipboardRead;
    memory.platform.writeClipboardText = &MaterialEditorSelfCheckClipboardWrite;
    canvas_->SetClipboard(memory);
    const usize before = nodes;
    canvas_->SelectAll();
    const bool copied = generic->IsEnabled(GenericCopyCommand) &&
                        generic->Execute(GenericCopyCommand) && !buffer.IsEmpty();
    MaterialEditorSelfExpect(canvas_->Model()->IsReadOnly() && copied,
                             "the read-only material graph copies its selection", passed);
    MaterialEditorSelfExpect(
        !generic->IsEnabled(GenericCutCommand) && !generic->IsEnabled(GenericPasteCommand) &&
            !generic->IsEnabled(GenericDeleteCommand) &&
            !generic->IsEnabled(GenericDuplicateCommand) &&
            !element->IsEnabled(GraphAutoArrangeCommand),
        "Cut, Paste, Delete, Duplicate and Auto Arrange are off in the read-only material graph",
        passed);
    // 꺼진 명령은 실행해도 그래프를 바꾸지 않는다(단축키 경로와 같은 목록).
    (void)generic->Execute(GenericPasteCommand);
    (void)generic->Execute(GenericDeleteCommand);
    MaterialEditorSelfExpect(CountNodes(nodes, results) && nodes == before,
                             "the read-only material graph keeps its nodes", passed);
    canvas_->ClearSelection();
    canvas_->SetClipboard(original);
    MaterialEditorSelfCheckClipboard = nullptr;
    return passed;
}

bool MaterialEditorWindow::SelfCheck(const PanelSelfCheckContext& context) noexcept {
    bool passed = true;
    const auto expect = [&passed](bool condition, StringView what) noexcept {
        return MaterialEditorSelfExpect(condition, what, passed);
    };
    if (!expect(HasModel() && commands_ && ElementCommands(),
                "the material editor window has its graph and command lists")) {
        return false;
    }

    if (IsFunctionWindow()) {
        return SelfCheckFunction(context);
    }

    expect(preview_ && preview_->SelfCheck(context), "the preview shows the material");
    if (!SelfCheckPreviewScene(context)) {
        passed = false;
    }

    // Home(세부 5): 결과 노드 하나가 골라지고 그 가운데가 보기 가운데이며 배율은 그대로다.
    const ui::CommandList& commands = *commands_;
    const int32 zoomBefore = canvas_->View().zoomLevel;
    const bool home = commands.IsEnabled(MaterialEditorHomeCommand) &&
                      commands.Execute(MaterialEditorHomeCommand);
    const OrderedSet<Guid>& selection = canvas_->Selection();
    Optional<Box2<float>> bounds;
    if (selection.Count() == 1) {
        bounds = canvas_->NodeBounds(*selection.begin());
    }

    const Vec2 size = canvas_->GetGeometry().size;
    const Vec2 center = canvas_->View().Center(size);
    expect(home && bounds.HasValue() && canvas_->View().zoomLevel == zoomBefore &&
               (center - bounds->Center()).Length() < MaterialEditorSelfCheckTolerance,
           "Home selects the result node and centres it at the same zoom");

    // 연결선 모양(세부 3): Line·Curve 명령이 모양과 체크 표시를 바꾼다.
    const bool line = commands.Execute(MaterialEditorLineWiresCommand);
    expect(line && canvas_->WireShape() == GraphWireShape::Line &&
               commands.IsChecked(MaterialEditorLineWiresCommand) &&
               !commands.IsChecked(MaterialEditorCurveWiresCommand),
           "the Line command draws line wires and checks Line");
    const bool curve = commands.Execute(MaterialEditorCurveWiresCommand);
    expect(curve && canvas_->WireShape() == GraphWireShape::Curve &&
               commands.IsChecked(MaterialEditorCurveWiresCommand) &&
               !commands.IsChecked(MaterialEditorLineWiresCommand),
           "the Curve command draws curve wires and checks Curve");

    // 읽기 전용 문서는 편집 검사 대신 꺼짐을 본다(ME1b4 세부 6).
    if (canvas_->Model()->IsReadOnly()) {
        if (!SelfCheckReadOnly()) {
            passed = false;
        }

        if (!SelfCheckPalette(context)) {
            passed = false;
        }

        if (!SelfCheckFind(context)) {
            passed = false;
        }

        if (!SelfCheckStats(context)) {
            passed = false;
        }

        return passed;
    }

    // 툴바 Auto Arrange(세부 4): 캔버스 GraphEditor 목록으로 실행되어 배치가 바뀌고 undo 하나로
    // 되돌아간다(선택 없이 그래프 전체 — Home이 고른 선택을 먼저 비운다).
    canvas_->ClearSelection();
    const SharedPtr<ui::CommandList> element = ElementCommands();
    Array<Vec2> before(allocator_);
    Array<Vec2> after(allocator_);
    Array<Vec2> restored(allocator_);
    const bool read = LayoutPositions(before);
    const bool arranged =
        element->IsEnabled(GraphAutoArrangeCommand) && element->Execute(GraphAutoArrangeCommand);
    expect(read && arranged && LayoutPositions(after) && !SameMaterialEditorLayout(before, after),
           "the toolbar Auto Arrange rearranges the material graph");
    const bool undone = canvas_->UndoEdit();
    expect(read && undone && LayoutPositions(restored) &&
               SameMaterialEditorLayout(before, restored),
           "one undo restores the material graph arrangement");

    // 클립보드(ME1c2b2): 노드 하나 복사·붙여넣기, 결과 노드는 빠진다.
    if (!SelfCheckClipboard()) {
        passed = false;
    }

    // 노드 메뉴(ME1e): 속성 있는 노드를 빈 곳·핀 끌기 메뉴로 만든다.
    if (!SelfCheckNodeMenu()) {
        passed = false;
    }

    // Palette(9장): 검색해 끌어 놓은 노드가 생기고 undo로 사라진다.
    if (!SelfCheckPalette(context)) {
        passed = false;
    }

    // 찾기(10장): 탭을 열어 찾고 결과에서 노드로 간다.
    if (!SelfCheckFind(context)) {
        passed = false;
    }

    // Stats(11장): 자원 수, 오류 줄과 노드 표지.
    if (!SelfCheckStats(context)) {
        passed = false;
    }

    // 결과 노드 핀(8장): 설정과 연결에 따라 핀이 바뀐다.
    if (!SelfCheckOutputPins(context)) {
        passed = false;
    }

    // 노드 속성(ME2b): 고른 노드를 Details에서 고치고 되돌린다.
    if (!SelfCheckNodeDetails(context)) {
        passed = false;
    }

    // 핀을 만드는 배열 원소(7.7절): Details에서 더한 원소가 새 핀을 갖는다.
    if (!SelfCheckPinElements(context)) {
        passed = false;
    }

    // Usage(7.6절): 사용 대상마다 체크 상자 한 줄이다.
    if (!SelfCheckUsages(context)) {
        passed = false;
    }

    // 노드 그림(12.5b절): 결과와 경고가 노드 안에 보인다.
    if (!SelfCheckNodePreviews(context)) {
        passed = false;
    }

    // 노드 보기(12.5b절): 고른 노드가 뷰포트의 메시에 보이고 멈추면 돌아온다.
    if (!SelfCheckNodeViewing(context)) {
        passed = false;
    }

    // 평면 화면(12.5c절): UI 도메인으로 바꾸면 3D 대신 보인다.
    if (!SelfCheckFlatPreview(context)) {
        passed = false;
    }

    // 그래프 정리(13.3절): 관련 없는 노드가 흐려지고, 쓰이지 않는 노드가 지워진다.
    if (!SelfCheckGraphTools(context)) {
        passed = false;
    }

    // 끌어 놓기(15.9절): 텍스처가 노드가 되고, 노드에 놓으면 그 텍스처가 된다.
    if (!SelfCheckAssetDrop(context)) {
        passed = false;
    }

    // 조건별 보기(14.3절): 고른 품질에서 쓰이지 않는 노드가 흐려진다.
    if (!SelfCheckPreviewState(context)) {
        passed = false;
    }

    // 노드 명령(13.4절): 상수를 파라미터로 바꾸고, 두 번 눌러 색을 고친다.
    if (!SelfCheckNodeActions(context)) {
        passed = false;
    }

    // 노드의 단추(15.9절): 핀을 더하고 연산과 타입의 메뉴를 연다.
    if (!SelfCheckNodeControls(context)) {
        passed = false;
    }

    // 파라미터 목록(13.5절): 더한 파라미터가 탭에 모이고 텍스처를 센다.
    if (!SelfCheckParameterTabs(context)) {
        passed = false;
    }

    if (!SelfCheckCalledParameters(context)) {
        passed = false;
    }

    if (!SelfCheckReroutes(context)) {
        passed = false;
    }

    // custom primitive data(13.6절): 번호의 목록과 미리보기 값.
    if (!SelfCheckPrimitiveData(context)) {
        passed = false;
    }

    // 레이어(15.8절): 새 레이어 노드의 배경과, 탭이 노드에 쓴 레이어.
    if (!SelfCheckLayers(context)) {
        passed = false;
    }

    // 적용(12.4절): 바꾼 뒤에만 Apply가 켜지고, Live Update를 끄면 미리보기가 멈춘다.
    if (!SelfCheckApply(context)) {
        passed = false;
    }

    return passed;
}

void MaterialEditorWindow::Release() noexcept {
    if (released_) {
        return;
    }

    released_ = true;
    StopDetails();
    ReleaseDraftValues();
    if (paletteFeed_) {
        paletteFeed_->Stop();
    }

    ReleaseDrop();
    ReleaseParameters();
    ReleasePrimitiveData();
    ReleaseLayers();
    ReleaseOverview();
    ReleaseReroutes();
    ReleaseGraphTools();
    ReleaseNodeViewing();
    ReleaseTitleBar();
    if (previewScene_) {
        previewScene_->Release();
    }

    if (preview_) {
        preview_->Release();
    }

    // 명령과 셸 연결점이 약하게 잡으므로 객체는 남긴다.
    if (apply_) {
        apply_->Stop();
    }

    ReleaseNodePreviews();
    ReleaseFind();
    ReleaseCode();
    if (platformStats_) {
        platformStats_->Release();
    }

    ReleaseStats();
    // 진단과 노드 그림이 놓은 뒤 임시 패키지를 버린다.
    standIn_.Reset();
    // 캔버스가 클립보드 문맥과 세션 모델에서 손을 뗀 뒤 문맥·모델을 놓는다(캔버스는 탭 생성기가
    // 쥐어 더 오래 살 수 있다 — 갤러리 쪽과 같은 순서).
    if (canvas_) {
        canvas_->SetPinPresenter({});
        canvas_->SetNodeControls({});
        canvas_->SetNodeInnerPins({});
        canvas_->SetNodePrepare({});
        canvas_->SetOnPreparePaste({});
        canvas_->SetClipboard({});
        (void)canvas_->SetModel({});
    }

    if (pins_) {
        pins_->Stop();
        pins_.Reset();
    }

    titles_.Reset();

    document_ = nullptr;
    edits_ = nullptr;
    assets_ = nullptr;
    material_ = {};
    clipboardText_.Reset();
    // 세부 내용이 놓이며 적던 값을 쓸 수 있고, 그 편집을 맞추는 데 모델의 id 발급이 든다.
    if (details_.release.IsBound()) {
        Delegate<void()> release = Move(details_.release);
        release.Execute();
    }

    // 창이 쥔 줄이 남아도 놓은 문서를 읽지 않는다.
    if (usages_) {
        usages_->Release();
    }

    model_.Reset();
    // 세부 내용이 대리 문서에서 손을 뗀 뒤 부순다.
    details_.retarget = {};
    nodeDetails_ = nullptr;
    parameterGroups_ = nullptr;
    callPins_ = nullptr;
    drop_ = nullptr;
    nodeAssets_ = nullptr;
    callGuard_ = nullptr;
    hostWindow_ = nullptr;
    // 노드 메뉴가 닫힌 뒤(모델을 뗀 뒤) 글을 놓는다.
    paletteFeed_ = nullptr;
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
