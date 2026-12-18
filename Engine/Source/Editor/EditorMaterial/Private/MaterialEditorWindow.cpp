#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "MaterialEditorWindow.h"

#include <EditorFramework/Shell/ShellExtensions.h>
#include <EditorMaterial/MaterialEditorIds.h>

#include "EditorMaterialLog.h"
#include "MaterialEditorCommands.h"

#include <Core/Containers/Array.h>
#include <Core/Delegate.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Text/NamePool.h>
#include <Core/Text/StringView.h>
#include <EditorBackend/AssetEditing/AssetDocument.h>
#include <EditorBackend/GraphEditing/GraphBinding.h>
#include <EditorBackend/GraphEditing/GraphEditing.h>
#include <GraphView/GraphCanvas.h>
#include <GraphView/GraphEditorCommandIds.h>
#include <GraphView/GraphSessionModel.h>
#include <GraphView/GraphVisualRegistry.h>
#include <Localization/Loc.h>
#include <Material/Material.generated.h>
#include <Material/Material.h>
#include <MaterialSchema/MaterialGraphTypes.h>
#include <NodeGraph/GraphDocument.h>
#include <NodeGraph/NodeTypeRegistry.h>
#include <TextLayout/TextLayoutModel.h>
#include <ToolElements/Docking/DockManager.h>
#include <UiCore/Brush.h>
#include <UiCore/ColorRef.h>
#include <UiCore/Styles/FontStyle.h>
#include <UiCore/Styles/StyleMetrics.h>
#include <UiCore/ThemeColors.h>
#include <UiFramework/Application/Commands.h>
#include <UiFramework/Layout/Frame.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiFramework/Text/TextLabel.h>

namespace rocks::editor {

namespace {

// 머티리얼 그래프 결합 필드 이름이다(Material::graph·layout — 5.8절).
constexpr StringView MaterialGraphField = "graph";
constexpr StringView MaterialLayoutField = "layout";
// 기본 배치다(5.8절 — 왼쪽 기둥 0.2, 그 안 위·아래 1:1, UE v17 두 stack에 계수가 없다 — 1.1절).
constexpr float MaterialEditorLeftColumnShare = 0.2f;
constexpr float MaterialEditorDetailsShare = 0.5f;
// Viewport 안내 글의 줄바꿈 폭이다(0 = 따로 정하지 않고 칸이 준 폭에서 나눈다 — TextLabel
// SetLayoutOptions).
constexpr float MaterialEditorHintWrapWidth = 0.0f;
// self-test Home 검사의 보기 가운데 허용 차이다(그래프 단위 — 배율 단계 반올림).
constexpr float MaterialEditorSelfCheckTolerance = 1.0f;

constexpr TextLiteral MaterialEditorViewportText = Loc("MaterialEditor.Tab.Viewport", "Viewport");
constexpr TextLiteral MaterialEditorDetailsText = Loc("MaterialEditor.Tab.Details", "Details");
constexpr TextLiteral MaterialEditorGraphText = Loc("MaterialEditor.Tab.Graph", "Graph");
constexpr TextLiteral MaterialEditorViewportHintText =
    Loc("MaterialEditor.Viewport.Hint",
        "Preview needs the editor viewport (ST9b) and the material preview session (MS5).");

// 탭 하나의 생성기다: 헤더는 탭 이름 레이블, 내용은 미리 만든 요소(닫았다 다시 열어도 같은 요소 —
// 창 내용이 쥔다). lease는 내용 코드를 독 영역이 사는 동안 보존한다(Details — Inspector).
Result<ui::DockTabSpawner> MakeMaterialTabSpawner(Allocator& allocator,
                                                  SharedPtr<ui::TextShaper> shaper,
                                                  TextLiteral title, SharedPtr<ui::Element> content,
                                                  ModuleLease lease = {}) noexcept {
    return ui::DockTabSpawner::TryCreateLambda(
        allocator,
        [shaper = Move(shaper), title, content = Move(content),
         lease = Move(lease)](Allocator& tabAllocator) noexcept -> Result<ui::DockTabViews> {
            auto header = ui::MakeStyledLabel(tabAllocator, shaper, Text(title), ui::FontStyle{});
            if (!header) {
                return Result<ui::DockTabViews>::Failure(header.Error());
            }

            return Result<ui::DockTabViews>::Success(
                {.header = SharedPtr<ui::Element>(header.Value()), .content = content});
        });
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

MaterialEditorWindow::MaterialEditorWindow(Allocator& allocator) noexcept : allocator_(allocator) {
}

MaterialEditorWindow::~MaterialEditorWindow() noexcept {
    Release();
}

Result<void> MaterialEditorWindow::Build(const MaterialEditorWindowArgs& args) noexcept {
    if (args.editor == nullptr || !args.commandSet || args.extensions == nullptr ||
        args.registry == nullptr || !args.visuals) {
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
        !editor.details.shaper) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // Details는 셸 세부 공장(Inspector)이 만든다 — 대상은 머티리얼 객체다(MED6).
    auto details = args.extensions->MakeAssetDetails(editor.details);
    if (!details) {
        return Result<void>::Failure(details.Error());
    }

    details_ = Move(details.Value());
    Result<void> built = BuildGraph(args);
    if (built) {
        built = BuildDocks(args);
    }

    if (built) {
        built = BuildCommands(args);
    }

    if (!built) {
        Release();
        return built;
    }

    return Result<void>::Success();
}

Result<void> MaterialEditorWindow::BuildGraph(const MaterialEditorWindowArgs& args) noexcept {
    const AssetEditorArgs& editor = *args.editor;
    const GraphBinding binding = MakeGraphBinding<Material, &Material::graph, &Material::layout>(
        *args.registry, MaterialGraphField, MaterialLayoutField);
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

    model_ = Move(model.Value());
    canvas_ = Move(canvas.Value());
    return Result<void>::Success();
}

Result<void> MaterialEditorWindow::BuildDocks(const MaterialEditorWindowArgs& args) noexcept {
    const SharedPtr<ui::TextShaper>& shaper = args.editor->details.shaper;
    auto docks = SharedPtr<ui::DockManager>::TryMake(allocator_, allocator_);
    auto hint = ui::MakeStyledLabel(allocator_, shaper, Text(MaterialEditorViewportHintText),
                                    ui::FontStyle{});
    auto frame = SharedPtr<ui::Frame>::TryMake(allocator_, allocator_);
    if (!docks || !hint || !frame) {
        return Result<void>::Failure(!docks ? docks.Error() : !hint ? hint.Error() : frame.Error());
    }

    // Viewport 자리 글이다(미리 보기는 ST9b·MS5): 가운데 정렬로 칸 폭에서 줄을 나누고, 빈 패널
    // 안내 글처럼 흐린 색이다(Reference Viewer 빈 글과 같음). 칸 가장자리와는 테마 간격 단계만큼
    // 띄운다.
    hint.Value()->SetColor(ui::ColorRef::FromTheme(ui::ThemeSlot::White25));
    if (auto wrapped = hint.Value()->SetLayoutOptions(MaterialEditorHintWrapWidth,
                                                      text::TextAlignment::Center, true);
        !wrapped) {
        return wrapped;
    }

    const float inset = ui::DefaultStyleMetrics().spacing.xLarge;
    ui::Brush none;
    none.mode = ui::BrushMode::None;
    if (auto built = frame.Value()->Construct({.content = SharedPtr<ui::Element>(hint.Value()),
                                               .brush = none,
                                               .padding = Vec4(inset, inset, inset, inset)});
        !built) {
        return built;
    }

    frame.Value()->SetContentAlignment(ui::StackAlignment::Center, ui::StackAlignment::Center);
    ui::DockManager& area = *docks.Value();
    area.SetTextShaper(shaper);
    auto viewportSpawner = MakeMaterialTabSpawner(allocator_, shaper, MaterialEditorViewportText,
                                                  SharedPtr<ui::Element>(frame.Value()));
    auto detailsSpawner = MakeMaterialTabSpawner(allocator_, shaper, MaterialEditorDetailsText,
                                                 details_.element, details_.lease);
    auto graphSpawner = MakeMaterialTabSpawner(allocator_, shaper, MaterialEditorGraphText,
                                               SharedPtr<ui::Element>(canvas_));
    if (!viewportSpawner || !detailsSpawner || !graphSpawner) {
        return Result<void>::Failure(!viewportSpawner  ? viewportSpawner.Error()
                                     : !detailsSpawner ? detailsSpawner.Error()
                                                       : graphSpawner.Error());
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

    // 기본 배치: 가운데 Graph, 왼쪽 기둥(위 Viewport·아래 Details), Viewport·Graph 탭 줄 숨김(UE).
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
        ready = area.SetHideTabWell(MaterialEditorViewportTab, true);
    }

    if (ready) {
        ready = area.SetHideTabWell(MaterialEditorGraphTab, true);
    }

    if (!ready) {
        return ready;
    }

    viewport_ = SharedPtr<ui::Element>(frame.Value());
    docks_ = Move(docks.Value());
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

    auto commands =
        MakeMaterialEditorCommandList(allocator_, args.commandSet, *args.editor->bindings,
                                      WeakPtr<GraphCanvas>(canvas_), output.Value());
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

bool MaterialEditorWindow::SelfCheck() noexcept {
    bool passed = true;
    const auto expect = [&passed](bool condition, StringView what) noexcept {
        if (!condition) {
            Log::Error(LogEditorMaterial, "Material editor self check failed: {Check}", what);
            passed = false;
        }

        return condition;
    };
    if (!expect(HasModel() && commands_ && ElementCommands(),
                "the material editor window has its graph and command lists")) {
        return false;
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
    return passed;
}

void MaterialEditorWindow::Release() noexcept {
    if (released_) {
        return;
    }

    released_ = true;
    // 캔버스가 세션 모델에서 손을 뗀 뒤 모델을 놓는다(갤러리 쪽과 같은 순서).
    if (canvas_) {
        (void)canvas_->SetModel({});
    }

    model_.Reset();
    if (details_.release.IsBound()) {
        Delegate<void()> release = Move(details_.release);
        release.Execute();
    }
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
