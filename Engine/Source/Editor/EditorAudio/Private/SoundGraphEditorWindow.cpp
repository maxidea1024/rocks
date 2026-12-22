#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "SoundGraphEditorWindow.h"

#include "SoundGraphEditorCommands.h"
#include "SoundPreviewPlayer.h"

#include <AssetDatabase/EditorPackageSet.h>
#include <Core/Delegate.h>
#include <Core/Move.h>
#include <Core/Text/NamePool.h>
#include <EditorAudio/SoundGraphEditorIds.h>
#include <EditorBackend/AssetEditing/AssetDocument.h>
#include <EditorBackend/AssetEditing/EditorAssetSession.h>
#include <EditorBackend/GraphEditing/GraphBinding.h>
#include <EditorBackend/GraphEditing/GraphEditing.h>
#include <EditorFramework/Shell/ShellExtensions.h>
#include <GraphView/GraphCanvas.h>
#include <GraphView/GraphSessionModel.h>
#include <GraphView/GraphVisualRegistry.h>
#include <Localization/Loc.h>
#include <NodeGraphTools/GraphText.h>
#include <Object/ObjectRegistry.h>
#include <SoundGraph/SoundGraph.generated.h>
#include <SoundGraph/SoundGraph.h>
#include <SoundGraph/SoundGraphPatch.generated.h>
#include <SoundGraph/SoundGraphPatch.h>
#include <SoundGraphTools/SoundDocumentNodeType.h>
#include <SoundGraphTools/SoundGraphNodeRegistry.h>
#include <ToolElements/Docking/DockManager.h>
#include <ToolElements/Docking/DockTabSpawners.h>
#include <UiFramework/Application/Commands.h>

namespace rocks::editor {

namespace {

// 두 에셋의 그래프 필드 이름이다.
constexpr StringView DocumentField = "document";
constexpr StringView LayoutField = "layout";
// 왼쪽 기둥의 폭 비율이다(UE MetaSound 편집기 기본 배치).
constexpr float LeftColumnShare = 0.15f;

constexpr TextLiteral DetailsTabText = Loc("SoundGraphEditor.Tab.Details", "Details");
constexpr TextLiteral GraphTabText = Loc("SoundGraphEditor.Tab.Graph", "Graph");

GraphBinding BindSoundGraph(SoundGraphEditorKind kind,
                            nodegraph::NodeTypeRegistry& registry) noexcept {
    if (kind == SoundGraphEditorKind::Patch) {
        return MakeGraphBinding<SoundGraphPatch, &SoundGraphPatch::document,
                                &SoundGraphPatch::layout>(registry, DocumentField, LayoutField);
    }

    return MakeGraphBinding<SoundGraph, &SoundGraph::document, &SoundGraph::layout>(
        registry, DocumentField, LayoutField);
}

} // namespace

SoundGraphEditorWindow::SoundGraphEditorWindow(Allocator& allocator) noexcept
    : allocator_(allocator), outputTypes_(allocator) {
}

SoundGraphEditorWindow::~SoundGraphEditorWindow() noexcept {
    Release();
}

Result<void> SoundGraphEditorWindow::Build(const SoundGraphEditorWindowArgs& args) noexcept {
    if (args.editor == nullptr || !args.commandSet || args.extensions == nullptr ||
        args.nodes == nullptr || !args.visuals || args.player == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // 셸의 그래프 편집 기반이나 명령 셋이 없으면 되돌리기·삭제 같은 기본 조작이 빠지므로 열지
    // 않는다.
    const AssetEditorArgs& editor = *args.editor;
    if (editor.graphs == nullptr || editor.graphCommands == nullptr || args.generic == nullptr ||
        args.graphEditor == nullptr) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    if (editor.bindings == nullptr || editor.details.document == nullptr ||
        editor.details.commands == nullptr || editor.details.object.IsNull() ||
        !editor.details.shaper || editor.details.assets == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    kind_ = args.kind;
    player_ = args.player;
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
    }

    return built;
}

Result<void> SoundGraphEditorWindow::BuildGraph(const SoundGraphEditorWindowArgs& args) noexcept {
    const AssetEditorArgs& editor = *args.editor;
    EditorPackageSet& packages = editor.details.assets->Packages();
    NamePool* names = packages.Registry().Names();
    if (names == nullptr) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    const DocumentId document = editor.details.document->Id();
    auto session = editor.graphs->Open(document, editor.details.object,
                                       BindSoundGraph(kind_, args.nodes->MutableRegistry()));
    if (!session) {
        return Result<void>::Failure(session.Error());
    }

    auto model =
        GraphSessionModel::TryMake(allocator_, *editor.graphs, *session.Value(),
                                   *editor.graphCommands, *editor.details.commands, document);
    if (!model) {
        return Result<void>::Failure(model.Error());
    }

    auto text = SharedPtr<nodegraph::GraphTextContext>::TryMake(
        allocator_, allocator_, *names, packages.Registry(), packages.Access());
    if (!text) {
        return Result<void>::Failure(text.Error());
    }

    auto canvas = SharedPtr<GraphCanvas>::TryMake(allocator_, allocator_, editor.details.shaper);
    if (!canvas) {
        return Result<void>::Failure(canvas.Error());
    }

    // 여기부터 실패하면 Release가 캔버스에서 모델을 뗀다.
    asset_ = session.Value()->GetAssetId();
    model_ = Move(model.Value());
    clipboardText_ = Move(text.Value());
    canvas_ = Move(canvas.Value());
    canvas_->SetVisuals(args.visuals);
    if (auto modeled = canvas_->SetModel(model_); !modeled) {
        return modeled;
    }

    canvas_->SetClipboard({.text = clipboardText_.Get(), .sourceAsset = asset_.value});
    return canvas_->SetCommands(args.generic, args.graphEditor, editor.bindings);
}

Result<void> SoundGraphEditorWindow::BuildDocks(const SoundGraphEditorWindowArgs& args) noexcept {
    const SharedPtr<ui::TextShaper>& shaper = args.editor->details.shaper;
    auto docks = SharedPtr<ui::DockManager>::TryMake(allocator_, allocator_);
    if (!docks) {
        return Result<void>::Failure(docks.Error());
    }

    auto details = ui::MakeDockTabSpawner(allocator_, shaper, DetailsTabText, details_.element,
                                          details_.lease);
    if (!details) {
        return Result<void>::Failure(details.Error());
    }

    auto graph =
        ui::MakeDockTabSpawner(allocator_, shaper, GraphTabText, SharedPtr<ui::Element>(canvas_));
    if (!graph) {
        return Result<void>::Failure(graph.Error());
    }

    ui::DockManager& area = *docks.Value();
    area.SetTextShaper(shaper);
    Result<void> ready =
        area.RegisterSpawner(SoundGraphEditorDetailsTab, Text(DetailsTabText), {},
                             ui::DockRole::Panel, true, true, Move(details.Value()));
    if (ready) {
        ready = area.RegisterSpawner(SoundGraphEditorGraphTab, Text(GraphTabText), {},
                                     ui::DockRole::Panel, true, true, Move(graph.Value()));
    }

    if (ready) {
        ready = area.OpenTab(SoundGraphEditorGraphTab);
    }

    if (ready) {
        ready = area.DockAtEdge(SoundGraphEditorDetailsTab, ui::DockSide::Left, LeftColumnShare);
    }

    if (ready) {
        ready = area.SetHideTabWell(SoundGraphEditorGraphTab, true);
    }

    if (ready) {
        docks_ = Move(docks.Value());
    }

    return ready;
}

Result<void>
SoundGraphEditorWindow::BuildCommands(const SoundGraphEditorWindowArgs& args) noexcept {
    // Home이 갈 출력 노드 종류다. 값 출력만 있는 Patch도 출력으로 간다.
    for (const soundgraph::SoundDocumentNodeType& type : soundgraph::SoundDocumentNodeTypes()) {
        if (type.role != soundgraph::SoundDocumentRole::Output &&
            type.role != soundgraph::SoundDocumentRole::ValueOutput) {
            continue;
        }

        auto name = args.nodes->Names().TryIntern(type.type);
        if (!name) {
            return Result<void>::Failure(name.Error());
        }

        if (auto added = outputTypes_.TryPushBack(name.Value()); !added) {
            return added;
        }
    }

    auto commands = MakeSoundGraphEditorCommandList(
        allocator_, {.set = args.commandSet,
                     .bindings = args.editor->bindings,
                     .canvas = WeakPtr<GraphCanvas>(canvas_),
                     .outputTypes = outputTypes_.View(),
                     .player = kind_ == SoundGraphEditorKind::Graph ? player_ : nullptr,
                     .asset = asset_});
    if (!commands) {
        return Result<void>::Failure(commands.Error());
    }

    commands_ = Move(commands.Value());
    return Result<void>::Success();
}

SharedPtr<ui::CommandList> SoundGraphEditorWindow::ElementCommands() const noexcept {
    return canvas_ ? canvas_->GraphEditorCommandList() : SharedPtr<ui::CommandList>();
}

void SoundGraphEditorWindow::Release() noexcept {
    if (released_) {
        return;
    }

    released_ = true;
    if (player_ != nullptr && !asset_.IsNull() && player_->IsPlaying(asset_)) {
        player_->Stop();
    }

    // 캔버스는 독 영역의 탭 생성기가 쥐어 이 객체보다 오래 산다. 문맥과 모델에서 먼저 뗀다.
    if (canvas_) {
        canvas_->SetClipboard({});
        (void)canvas_->SetModel({});
    }

    clipboardText_.Reset();
    model_.Reset();
    if (details_.release.IsBound()) {
        const Delegate<void()> release = Move(details_.release);
        release.Execute();
    }
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
