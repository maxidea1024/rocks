#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "MaterialEditorWindow.h"

#include "EditorMaterialLog.h"
#include "Functions/MaterialFunctionDeleteQuestion.h"
#include "GraphTools/MaterialGraphTools.h"
#include "GraphTools/MaterialNodeActions.h"
#include "GraphTools/MaterialNodeOpener.h"
#include "MaterialDiagnosticPlace.h"
#include "MaterialEditorIcons.h"
#include "MaterialNodeAssets.h"
#include "MaterialSelfCheckMenus.h"
#include "Preview/MaterialPreview.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <EditorBackend/AssetEditing/EditorAssetSession.h>
#include <EditorFramework/Shell/PanelSelfCheckContext.h>
#include <EditorMaterial/MaterialEditorIds.h>
#include <GraphView/GraphCanvas.h>
#include <GraphView/GraphSessionModel.h>
#include <Localization/Loc.h>
#include <NodeGraph/GraphReadView.h>
#include <ToolElements/Docking/DockManager.h>
#include <UiFramework/Application/Commands.h>

// 머티리얼 편집기 창에 그래프 정리 도구를 잇는 부분이다(Docs/Design/MaterialEditor 13.3절 ME7a).
namespace rocks::editor {

namespace {

// self-check가 더하는 두 노드다. 아무 데도 잇지 않으므로 서로와 결과에 관련이 없다.
constexpr StringView GraphToolsCheckNode = "Constant3";
constexpr Vec2 GraphToolsCheckPlaces[] = {{-160, -120}, {-160, 100}};
constexpr usize GraphToolsCheckCount = sizeof(GraphToolsCheckPlaces) / sizeof(Vec2);
constexpr StringView GraphToolsUnrelatedCapture = "MaterialHideUnrelated.ppm";
constexpr StringView GraphToolsPinsCapture = "MaterialHideUnconnectedPins.ppm";
constexpr StringView GraphToolsCleanMenuCapture = "MaterialCleanGraphMenu.ppm";
constexpr StringView GraphToolsOptionsCapture = "MaterialHideUnrelatedOptions.ppm";

// 그래프의 모서리 글이다(UE FMaterialEditor::GetGraphAppearance).
constexpr TextLiteral MaterialCornerText = Loc("MaterialEditor.Corner.Material", "MATERIAL");
constexpr TextLiteral FunctionCornerText =
    Loc("MaterialEditor.Corner.Function", "MATERIAL FUNCTION");
constexpr TextLiteral LayerCornerText = Loc("MaterialEditor.Corner.Layer", "MATERIAL LAYER");
constexpr TextLiteral LayerBlendCornerText =
    Loc("MaterialEditor.Corner.LayerBlend", "MATERIAL LAYER BLEND");

constexpr const TextLiteral& CornerTextOf(MaterialSubjectKind kind) noexcept {
    switch (kind) {
    case MaterialSubjectKind::Function:
        return FunctionCornerText;
    case MaterialSubjectKind::Layer:
        return LayerCornerText;
    case MaterialSubjectKind::LayerBlend:
        return LayerBlendCornerText;
    case MaterialSubjectKind::Material:
        break;
    }

    return MaterialCornerText;
}

} // namespace

ui::Element& MaterialEditorWindow::WindowRoot() const noexcept {
    return FindWindowRoot(*docks_);
}

Result<void> MaterialEditorWindow::BuildGraphTools(const MaterialEditorWindowArgs& args) noexcept {
    auto tools = SharedPtr<MaterialGraphTools>::TryMake(allocator_, allocator_);
    if (!tools) {
        return Result<void>::Failure(tools.Error());
    }

    tools_ = Move(tools.Value());
    if (auto started = tools_->Start({.canvas = canvas_,
                                      .assets = nodeAssets_.Get(),
                                      .catalog = args.catalog,
                                      .preferences = args.preferences,
                                      .shaper = args.editor->details.shaper,
                                      .outputType = outputType_});
        !started) {
        return started;
    }

    auto actions = SharedPtr<MaterialNodeActions>::TryMake(allocator_, allocator_);
    if (!actions) {
        return Result<void>::Failure(actions.Error());
    }

    actions_ = Move(actions.Value());
    if (auto started = actions_->Start({.canvas = canvas_,
                                        .docks = docks_,
                                        .find = find_,
                                        .viewing = viewing_,
                                        .pins = pins_,
                                        .assets = nodeAssets_.Get(),
                                        .catalog = args.nodes,
                                        .favorites = args.favorites});
        !started) {
        return started;
    }

    if (IsFunctionWindow()) {
        auto question = UniquePtr<MaterialFunctionDeleteQuestion>::TryMake(allocator_, allocator_);
        if (!question) {
            return Result<void>::Failure(question.Error());
        }

        deleteQuestion_ = Move(question.Value());
        if (auto started = deleteQuestion_->Start(
                {.canvas = canvas_,
                 .catalog = args.nodes,
                 .asksOutputs = subjectKind_ == MaterialSubjectKind::Function,
                 .shaper = args.editor->details.shaper});
            !started) {
            return started;
        }
    }

    canvas_->SetCornerText(Text(CornerTextOf(subjectKind_)));
    // 머티리얼 그래프는 상태 글을 쓰지 않는다(UE FMaterialEditor의 ShowGraphStateOverlay 끔).
    canvas_->SetShowsReadOnlyText(false);

    auto opener = SharedPtr<MaterialNodeOpener>::TryMake(allocator_, allocator_);
    if (!opener) {
        return Result<void>::Failure(opener.Error());
    }

    opener_ = Move(opener.Value());
    const AssetDetailsArgs& details = args.editor->details;
    return opener_->Start(
        {.canvas = canvas_,
         .actions = actions_,
         .catalog = args.nodes,
         .adjust = GraphNodeEditing::PropertyChangeHandler::CreateLambda(
             [this](GraphNodePropertyChange& change) noexcept { return AdjustNodeEdit(change); }),
         .index = &details.assets->Service().Index(),
         .browsing = details.browsing,
         .kinds = details.kinds,
         .notifications = args.notifications,
         .reveal = args.reveal,
         .shaper = details.shaper});
}

bool MaterialEditorWindow::RevealNode(Guid node) noexcept {
    if (released_ || !CanReadGraph()) {
        return false;
    }

    Guid graph{};
    {
        auto read = model_->Read();
        const MaterialNodePlaceInGraph place =
            read ? FindMaterialNode(read.Value().View().Document(), node)
                 : MaterialNodePlaceInGraph{};
        if (place.graph == nullptr) {
            return false;
        }

        graph = place.graph->id;
    }

    if (auto shown = docks_->InvokeTab(MaterialEditorGraphTab); !shown) {
        Log::Warning(LogEditorMaterial, "The Graph tab could not come forward ({Error})",
                     ErrorCodeName(shown.Error()));
    }

    return canvas_->ShowNodes(graph, Span<const Guid>(&node, 1));
}

void MaterialEditorWindow::ReleaseGraphTools() noexcept {
    if (deleteQuestion_) {
        deleteQuestion_->Stop();
    }

    if (opener_) {
        opener_->Stop();
    }

    if (tools_) {
        tools_->Stop();
    }

    if (actions_) {
        actions_->Stop();
    }
}

bool MaterialEditorWindow::SelfCheckGraphTools(const PanelSelfCheckContext& context) noexcept {
    if (!preview_->CanSelfCheck(context) || canvas_->Model()->IsReadOnly()) {
        return true;
    }

    bool passed = true;
    const auto expect = [&passed](bool condition, StringView what) noexcept {
        if (!condition) {
            Log::Error(LogEditorMaterial, "Material graph tools self check failed: {Check}", what);
            passed = false;
        }

        return condition;
    };
    const auto draw = [&]() noexcept {
        // self-test의 프레임은 확장의 갱신을 부르지 않을 수 있다.
        Update();
        return context.drawFrames.Execute();
    };
    const auto countNodes = [this]() noexcept {
        usize nodes = 0;
        usize results = 0;
        (void)CountNodes(nodes, results);
        return nodes;
    };

    // 저장된 사용자 설정을 끝에 되돌린다.
    const bool hidUnrelated = tools_->Unrelated().IsHiding();
    const bool hidPins = tools_->HidesUnconnectedPins();
    tools_->SetHidesUnrelated(false);
    tools_->SetHidesUnconnectedPins(false);
    canvas_->ClearSelection();
    const usize before = countNodes();
    Guid added[GraphToolsCheckCount]{};
    usize edits = 0;
    usize selected = 0;
    for (const Vec2 place : GraphToolsCheckPlaces) {
        if (!AddNodeFromMenu({}, GraphToolsCheckNode, place)) {
            break;
        }

        // 더한 노드는 선택을 확인하지 못해도 끝에서 되돌린다.
        ++edits;
        if (canvas_->Selection().Count() != 1) {
            break;
        }

        added[selected] = *canvas_->Selection().begin();
        ++selected;
    }

    if (expect(selected == GraphToolsCheckCount, "two unconnected nodes can be added")) {
        // 마지막에 더한 노드가 골라져 있다.
        expect(draw() && !canvas_->IsFaded(added[0]), "every node is clear at first");
        expect(commands_->Execute(MaterialEditorHideUnrelatedCommand) &&
                   commands_->IsChecked(MaterialEditorHideUnrelatedCommand) && draw() &&
                   canvas_->IsFaded(added[0]) && !canvas_->IsFaded(added[1]),
               "Hide Unrelated fades the unrelated node only");
        expect(context.capture.Execute(GraphToolsUnrelatedCapture),
               "the faded graph can be captured");
        ui::Element& window = WindowRoot();
        expect(CaptureSettingsMenu(window, GraphToolsOptionsCapture, context),
               "the Hide Unrelated options menu opens");
        canvas_->ClearSelection();
        expect(draw() && !canvas_->IsFaded(added[0]), "nothing is faded without a selection");
        expect(commands_->Execute(MaterialEditorHideUnrelatedCommand) &&
                   !commands_->IsChecked(MaterialEditorHideUnrelatedCommand),
               "Hide Unrelated turns off");

        expect(commands_->Execute(MaterialEditorHideUnconnectedPinsCommand) && draw() &&
                   context.capture.Execute(GraphToolsPinsCapture),
               "the unconnected pins can be hidden");
        expect(CaptureIconMenu(window, MaterialEditorCleanGraphIcon, GraphToolsCleanMenuCapture,
                               context),
               "the Clean Graph menu opens");
        expect(commands_->Execute(MaterialEditorHideUnconnectedPinsCommand) &&
                   !tools_->HidesUnconnectedPins(),
               "the unconnected pins come back");

        // 지운 것이 없으면 되돌릴 편집도 없다(더한 노드를 되돌리지 않게 한다).
        const usize full = countNodes();
        const bool ran = commands_->Execute(MaterialEditorCleanUpCommand);
        const usize left = countNodes();
        expect(ran && left <= before, "Clean Up removes the unused nodes");
        if (left < full) {
            expect(canvas_->UndoEdit() && countNodes() == full,
                   "one undo restores the removed nodes");
        }
    }

    bool undone = true;
    for (; edits > 0; --edits) {
        undone = canvas_->UndoEdit() && undone;
    }

    expect(undone && countNodes() == before, "the added nodes can be undone");
    tools_->SetHidesUnrelated(hidUnrelated);
    tools_->SetHidesUnconnectedPins(hidPins);
    return passed;
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
