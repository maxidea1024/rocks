#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "MaterialEditorWindow.h"

#include "EditorMaterialLog.h"
#include "MaterialDiagnosis.h"
#include "MaterialEditorCommands.h"
#include "MaterialStatsListing.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <EditorBackend/AssetEditing/EditorAssetSession.h>
#include <EditorBackend/Documents/EditDocument.h>
#include <EditorFramework/MessageLog/MessageLogListView.h>
#include <EditorFramework/Shell/PanelSelfCheckContext.h>
#include <EditorMaterial/MaterialEditorIds.h>
#include <GraphView/GraphCanvas.h>
#include <GraphView/GraphNodeElement.h>
#include <GraphView/GraphSessionModel.h>
#include <Localization/Loc.h>
#include <MaterialCook/MaterialCookCatalog.h>
#include <PlatformWindow/Clipboard.h>
#include <ToolElements/Docking/DockManager.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Application/Commands.h>
#include <UiFramework/Text/TextLabel.h>

// 머티리얼 편집기 창의 Stats 탭이다(Docs/Design/MaterialEditor 11장).
namespace rocks::editor {

namespace {

constexpr TextLiteral MaterialStatsEmptyText =
    Loc("MaterialEditor.Stats.Empty", "No errors or warnings");
constexpr TextLiteral MaterialStatsNoTargetText =
    Loc("MaterialEditor.Stats.NoTarget",
        "This material cannot be checked: the target profile could not be read. See the Output "
        "Log.");
constexpr TextLiteral MaterialStatsFailedText =
    Loc("MaterialEditor.Stats.Failed",
        "This material could not be checked ({Error}). See the Output Log.");

// self-check가 만드는 노드다. 입력이 빠지면 번역 오류다.
constexpr StringView MaterialStatsSelfCheckNode = "Normalize";
// 번역에 들지 않게 떼어 두는 노드와 그 자리다(보기 가운데에서).
constexpr StringView MaterialStatsSelfCheckLooseNode = "Constant";
constexpr Vec2 MaterialStatsSelfCheckLoosePlace{0, 120};
constexpr StringView MaterialStatsCapture = "MaterialStats.ppm";
constexpr StringView MaterialStatsErrorsCapture = "MaterialStatsErrors.ppm";

} // namespace

Result<void> MaterialEditorWindow::BuildStats(const MaterialEditorWindowArgs& args) noexcept {
    auto listing = UniquePtr<MaterialStatsListing>::TryMake(allocator_, canvas_);
    auto view = SharedPtr<MessageLogListView>::TryMake(allocator_, allocator_);
    if (!listing || !view) {
        return Result<void>::Failure(!listing ? listing.Error() : view.Error());
    }

    if (auto ready = view.Value()->Initialize(
            {.shaper = args.editor->details.shaper,
             .platform = {.writeClipboardText = &platform::WriteClipboardText},
             .hasFilter = false,
             .emptyText = Text(MaterialStatsEmptyText)});
        !ready) {
        return ready;
    }

    stats_ = Move(listing.Value());
    statsView_ = Move(view.Value());
    if (args.catalog != nullptr && args.target) {
        auto diagnosis = UniquePtr<MaterialDiagnosis>::TryMake(
            allocator_, allocator_,
            MaterialDiagnosis::Sources{.packages = args.editor->details.assets->Packages(),
                                       .catalog = *args.catalog,
                                       .material = material_,
                                       .target = *args.target});
        if (!diagnosis) {
            return Result<void>::Failure(diagnosis.Error());
        }

        diagnosis_ = Move(diagnosis.Value());
    } else {
        stats_->ShowProblem(Text(MaterialStatsNoTargetText));
    }

    statsView_->SetSource(stats_.Get());
    return Result<void>::Success();
}

void MaterialEditorWindow::ReleaseStats() noexcept {
    // 목록은 탭 생성기가 쥐어 더 오래 살 수 있다.
    if (statsView_) {
        statsView_->SetSource(nullptr);
    }

    stats_.Reset();
    diagnosis_.Reset();
}

void MaterialEditorWindow::Update() noexcept {
    if (released_) {
        return;
    }

    canvas_->SyncReadOnly();
    if (NeedsDiagnosis()) {
        Diagnose();
    }
}

bool MaterialEditorWindow::NeedsDiagnosis() const noexcept {
    if (released_ || !diagnosis_ || !docks_ || document_->OpenDrags() != 0 ||
        model_->InteractionOwner() != nullptr) {
        return false;
    }

    return document_->Revision() != diagnosedRevision_ || diagnosis_->HasDependencyChanges();
}

void MaterialEditorWindow::Diagnose() noexcept {
    // 실패해도 같은 문서를 프레임마다 다시 하지 않는다.
    diagnosedRevision_ = document_->Revision();
    auto changed = diagnosis_->Update();
    if (!changed) {
        Log::Warning(LogEditorMaterial, "The material {Asset} could not be checked ({Error})",
                     asset_, ErrorCodeName(changed.Error()));
        stats_->ShowProblem(Text::Format(
            MaterialStatsFailedText, {{"Error", Text::FromValue(ErrorCodeName(changed.Error()))}}));
        (void)canvas_->SetDiagnostics({});
        statsView_->Refresh();
        return;
    }

    const MaterialDiagnosisChange change = changed.Value();
    // 앞서 실패했으면 같은 결과라도 다시 보인다.
    const bool restored = !stats_->IsShowing();
    if (!change.IsAny() && !restored) {
        return;
    }

    stats_->Show(*diagnosis_);
    statsView_->Refresh();
    // 표지를 바꾸면 노드를 모두 다시 만드므로 진단이 바뀐 때만 한다.
    if (change.diagnostics) {
        if (auto marked = canvas_->SetDiagnostics(diagnosis_->Diagnostics().items.View());
            !marked) {
            Log::Warning(LogEditorMaterial,
                         "The material diagnostics could not be shown on the nodes ({Error})",
                         ErrorCodeName(marked.Error()));
        }
    }

    if (change.errors && diagnosis_->ErrorCount() != 0) {
        RevealStats();
    }
}

void MaterialEditorWindow::RevealStats() noexcept {
    // 옆줄에 접어 둔 탭은 그대로 둔다. 서랍을 열면 그래프를 가리고 초점이 옮겨 간다.
    if (docks_->IsActive(MaterialEditorStatsTab) ||
        docks_->SidebarSide(MaterialEditorStatsTab) != ui::DockSidebarSide::None) {
        return;
    }

    if (auto opened = docks_->OpenTab(MaterialEditorStatsTab); !opened) {
        Log::Warning(LogEditorMaterial, "The Stats tab could not be opened ({Error})",
                     ErrorCodeName(opened.Error()));
    }
}

bool MaterialEditorWindow::SelfCheckStats(const PanelSelfCheckContext& context) noexcept {
    if (!context.drawFrames.IsBound()) {
        return true;
    }

    bool passed = true;
    const auto expect = [&passed](bool condition, StringView what) noexcept {
        if (!condition) {
            Log::Error(LogEditorMaterial, "Material stats self check failed: {Check}", what);
            passed = false;
        }

        return condition;
    };
    const auto settle = [&]() noexcept {
        Update();
        return context.drawFrames.Execute();
    };
    const auto capture = [&](StringView name) noexcept {
        return !context.capture.IsBound() || context.capture.Execute(name);
    };
    const bool settled = settle();
    if (!expect(settled && diagnosis_ && docks_->IsActive(MaterialEditorStatsTab) &&
                    diagnosis_->Statistics() && diagnosis_->ErrorCount() == 0 &&
                    statsView_->StatusLabel()->GetVisibility() == ui::Visibility::Visible,
                "the Stats tab shows the statistics of a material without errors")) {
        return false;
    }

    if (canvas_->Model()->IsReadOnly()) {
        return passed;
    }

    expect(capture(MaterialStatsCapture), "the Stats tab can be captured");
    // 탭을 닫고 초점을 캔버스에 둔 채 오류를 만든다. 탭이 스스로 열리고 초점은 남아야 한다.
    ui::Application* app = ui::Application::Find(*canvas_);
    const Optional<GraphPinRef> input = ResultFirstInput();
    const bool toggled = commands_->IsChecked(MaterialEditorStatsCommand) &&
                         commands_->Execute(MaterialEditorStatsCommand) &&
                         !docks_->IsOpen(MaterialEditorStatsTab) &&
                         !commands_->IsChecked(MaterialEditorStatsCommand);
    expect(toggled, "the Stats command closes the tab");
    if (!expect(app != nullptr && input.HasValue(), "the material graph has a result node")) {
        return false;
    }

    const GraphPinRef pins[] = {*input};
    canvas_->ClearSelection();
    if (!expect(AddNodeFromMenu(pins, MaterialStatsSelfCheckNode) &&
                    canvas_->Selection().Count() == 1,
                "a node without its input can be wired to the result node")) {
        return false;
    }

    const Guid node = *canvas_->Selection().begin();
    canvas_->ClearSelection();
    (void)app->SetFocus(0, *canvas_);
    const bool failed = settle();
    const GraphNodeElement* element = canvas_->FindNodeElement(node);
    expect(failed && diagnosis_->ErrorCount() != 0 && !diagnosis_->Statistics() &&
               element != nullptr && element->Content().marked,
           "a missing input is an error in the list and on the node");
    expect(docks_->IsActive(MaterialEditorStatsTab) && app->HasAnyUserFocus(*canvas_),
           "a new error opens the Stats tab and leaves the focus on the graph");
    const bool opened = statsView_->SelectRow(0).IsOk() && statsView_->CanOpenSelected();
    if (opened) {
        statsView_->OpenSelected();
    }

    expect(opened && canvas_->IsSelected(node) && context.drawFrames.Execute() &&
               capture(MaterialStatsErrorsCapture),
           "opening an error leads to its node");
    // 오류가 그대로인 편집은 사용자가 닫은 탭을 다시 열지 않는다.
    canvas_->ClearSelection();
    const bool edited =
        commands_->Execute(MaterialEditorStatsCommand) &&
        AddNodeFromMenu({}, MaterialStatsSelfCheckLooseNode, MaterialStatsSelfCheckLoosePlace) &&
        settle();
    expect(edited && diagnosis_->ErrorCount() != 0 && !docks_->IsOpen(MaterialEditorStatsTab),
           "an edit that keeps the errors leaves a closed Stats tab closed");
    canvas_->ClearSelection();
    expect(edited && canvas_->UndoEdit() && canvas_->UndoEdit() && settle() &&
               diagnosis_->ErrorCount() == 0 && diagnosis_->Statistics() &&
               !docks_->IsOpen(MaterialEditorStatsTab),
           "undoing the edits removes the error");
    expect(commands_->Execute(MaterialEditorStatsCommand) &&
               docks_->IsActive(MaterialEditorStatsTab) && context.drawFrames.Execute(),
           "the Stats command opens the tab again");
    return passed;
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
