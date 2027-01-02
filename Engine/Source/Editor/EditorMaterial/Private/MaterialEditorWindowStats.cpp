#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "MaterialEditorWindow.h"

#include "Apply/MaterialApplyFlow.h"
#include "Code/MaterialCodeTab.h"
#include "EditorMaterialLog.h"
#include "Functions/MaterialFunctionStandIn.h"
#include "GraphTools/MaterialGraphTools.h"
#include "MaterialDiagnosis.h"
#include "MaterialEditorCommands.h"
#include "MaterialPaletteFeed.h"
#include "MaterialPinPresenter.h"
#include "MaterialStatsListing.h"
#include "NodePreviews/MaterialNodePreviews.h"
#include "NodeTitles/MaterialAssetTitles.h"
#include "Overview/MaterialOverviewTab.h"
#include "Parameters/MaterialParametersTab.h"
#include "PlatformStats/MaterialPlatformStatsPanel.h"
#include "Preview/MaterialPreview.h"
#include "Layers/MaterialLayersTab.h"
#include "PrimitiveData/MaterialPrimitiveDataTab.h"
#include "Reroutes/MaterialRerouteTab.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <EditorBackend/AssetEditing/EditorAssetSession.h>
#include <EditorBackend/Commands/CommandTypes.h>
#include <EditorBackend/Commands/EditCommands.h>
#include <EditorBackend/Documents/EditDocument.h>
#include <EditorBackend/GraphEditing/GraphNodeEditing.h>
#include <EditorBackend/Transactions/TransactionHistory.h>
#include <EditorFramework/MessageLog/MessageLogListView.h>
#include <EditorFramework/Shell/PanelSelfCheckContext.h>
#include <EditorFramework/Shell/ShellAppliedEdits.h>
#include <EditorMaterial/MaterialEditorIds.h>
#include <GraphView/GraphCanvas.h>
#include <GraphView/GraphNodeElement.h>
#include <GraphView/GraphSessionModel.h>
#include <Localization/Loc.h>
#include <MaterialCook/MaterialCookCatalog.h>
#include <MaterialSchema/MaterialOutputPins.h>
#include <Object/PropertyPath.h>
#include <Platform/Clock.h>
#include <PlatformWindow/Clipboard.h>
#include <ShaderCompiler/DevelopmentMaterialBundles.h>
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
// 번역은 되지만 셰이더 컴파일이 실패하는 노드다.
constexpr StringView MaterialStatsSelfCheckCustom = "Custom Hlsl";
constexpr StringView MaterialStatsSelfCheckCode = "properties.code";
constexpr StringView MaterialStatsSelfCheckBadCode = "return UndeclaredSelfCheckValue;";
constexpr StringView MaterialStatsShaderErrorCapture = "MaterialStatsShaderError.ppm";
// 셰이더 컴파일을 기다리는 한도다(초). 캐시가 빈 첫 실행은 오래 걸린다.
constexpr double MaterialStatsShaderErrorSeconds = 300.0;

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
    stats_->SetOpener(opener_);
    statsView_ = Move(view.Value());
    if (args.catalog != nullptr && args.target) {
        auto diagnosis = UniquePtr<MaterialDiagnosis>::TryMake(
            allocator_, allocator_,
            MaterialDiagnosis::Sources{.packages = args.editor->details.assets->Packages(),
                                       .catalog = *args.catalog,
                                       .material = material_,
                                       .target = *args.target,
                                       .shaders = &shader::DevelopmentMaterialBundles(),
                                       .titles = titles_.Get(),
                                       .applied = args.editor->appliedEdits,
                                       .edited = asset_,
                                       .standIn = standIn_.Get()});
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
    UpdateTitleBar();
    // 아래의 모든 것이 맞춘 핀을 읽는다.
    UpdateCallPins();
    UpdateDraftValues();
    pins_->FollowAssets();
    tools_->Update();
    paletteFeed_->Update();
    UpdateNodeViewing();
    if (preview_) {
        preview_->Update();
    }

    if (nodePreviews_) {
        nodePreviews_->Update(CanReadGraph());
    }

    if (parameters_) {
        parameters_->Update(CanReadGraph(), IsShowingParameters());
    }

    if (primitiveData_) {
        primitiveData_->Update(CanReadGraph(), IsShowingPrimitiveData());
    }

    if (layers_) {
        layers_->Update(CanReadGraph(), IsShowingLayers());
    }

    if (overview_) {
        overview_->Update(CanReadGraph(), IsShowingOverview());
    }

    if (reroutes_) {
        reroutes_->Update(CanReadGraph(), IsShowingReroutes());
    }

    DropMissingDetailsNode();
    UpdateDiagnosis();
    UpdateCode();
    UpdatePlatformStats();
}

void MaterialEditorWindow::UpdateDiagnosis() noexcept {
    if (!CanDiagnose()) {
        return;
    }

    if (WantsDiagnosis()) {
        RefreshDiagnosis();
    } else if (HasNewDiagnosisText()) {
        ShowDiagnosis(diagnosis_->UpdateShaderErrors());
    }
}

void MaterialEditorWindow::RefreshDiagnosis() noexcept {
    const bool isStale = IsDiagnosisStale();
    if (isStale || diagnosis_->HasViewChange()) {
        // 실패해도 같은 문서를 프레임마다 다시 하지 않는다.
        diagnosedRevision_ = document_->Revision();
        // 볼 노드만 바뀌면 형식마다의 번역은 그대로다.
        diagnosisCount_ += isStale || diagnosisCount_ == 0 ? 1 : 0;
        ShowDiagnosis(diagnosis_->Update());
    } else if (HasNewDiagnosisText()) {
        ShowDiagnosis(diagnosis_->UpdateShaderErrors());
    }
}

bool MaterialEditorWindow::HasNewDiagnosisText() const noexcept {
    return diagnosis_->HasShaderChanges() || diagnosis_->HasNameChanges();
}

bool MaterialEditorWindow::CanReadGraph() const noexcept {
    return !released_ && document_->OpenDrags() == 0 && model_->InteractionOwner() == nullptr;
}

bool MaterialEditorWindow::CanDiagnose() const noexcept {
    return CanReadGraph() && diagnosis_ && docks_;
}

bool MaterialEditorWindow::WantsDiagnosis() const noexcept {
    // 볼 노드를 바꾸면 Live Update가 꺼져 있어도 지금 그래프가 사본에 간다.
    return ((apply_->IsLive() || diagnosedRevision_ == 0) && IsDiagnosisStale()) ||
           diagnosis_->HasViewChange();
}

bool MaterialEditorWindow::IsDiagnosisStale() const noexcept {
    return document_->Revision() != diagnosedRevision_ || diagnosis_->HasDependencyChanges();
}

bool MaterialEditorWindow::NeedsDiagnosis() const noexcept {
    return CanDiagnose() && (WantsDiagnosis() || HasNewDiagnosisText());
}

bool MaterialEditorWindow::NeedsFrames() const noexcept {
    return NeedsDiagnosis() || (preview_ && !released_ && preview_->NeedsFrames()) ||
           (nodePreviews_ && !released_ && nodePreviews_->NeedsFrames(CanReadGraph())) ||
           (parameters_ && !released_ &&
            parameters_->NeedsFrames(CanReadGraph(), IsShowingParameters())) ||
           (primitiveData_ && !released_ &&
            primitiveData_->NeedsFrames(CanReadGraph(), IsShowingPrimitiveData())) ||
           (layers_ && !released_ && layers_->NeedsFrames(CanReadGraph(), IsShowingLayers())) ||
           (overview_ && !released_ &&
            overview_->NeedsFrames(CanReadGraph(), IsShowingOverview())) ||
           (reroutes_ && !released_ &&
            reroutes_->NeedsFrames(CanReadGraph(), IsShowingReroutes())) ||
           (!released_ && (CodeNeedsFrames() || PlatformStatsNeedFrames() || CallPinsNeedFrames() ||
                           DraftValuesNeedFrames()));
}

void MaterialEditorWindow::ShowDiagnosis(const Result<MaterialDiagnosisChange>& changed) noexcept {
    diagnosed_ = changed.IsOk();
    if (!changed) {
        Log::Warning(LogEditorMaterial, "The material {Asset} could not be checked ({Error})",
                     asset_, ErrorCodeName(changed.Error()));
        stats_->ShowProblem(Text::Format(
            MaterialStatsFailedText, {{"Error", Text::FromValue(ErrorCodeName(changed.Error()))}}));
        (void)canvas_->SetDiagnostics({});
        statsView_->Refresh();
        preview_->SetShaderCount(0);
        return;
    }

    const MaterialDiagnosisChange change = changed.Value();
    // 앞서 실패했으면 같은 결과라도 다시 보인다.
    const bool restored = !stats_->IsShowing();
    if (change.shaderCount || restored) {
        // 함수의 셰이더 수는 부르는 머티리얼이 정한다.
        preview_->SetShaderCount(IsFunctionWindow() ? 0 : diagnosis_->ShaderCount());
    }

    if (!change.IsAny() && !restored) {
        return;
    }

    stats_->Show(*diagnosis_);
    statsView_->Refresh();
    // 실패하면 표지를 뗐으므로 되돌린다.
    if (change.marks || restored) {
        if (auto marked = canvas_->SetDiagnostics(diagnosis_->Marks().items.View()); !marked) {
            Log::Warning(LogEditorMaterial,
                         "The material diagnostics could not be shown on the nodes ({Error})",
                         ErrorCodeName(marked.Error()));
        }
    }

    if (change.newErrors) {
        RevealStats();
    }
}

void MaterialEditorWindow::RevealStats() noexcept {
    // 그래프를 고치는 도중이다. 옆줄에 접어 둔 탭은 그대로 두고, 창을 새로 열거나 앞으로 내지
    // 않는다 (그래프를 가리고 초점이 옮겨 간다). 오류는 노드에도 보인다.
    if (docks_->IsActiveInGroup(MaterialEditorStatsTab)) {
        return;
    }

    if (auto opened = docks_->ShowInGroup(MaterialEditorStatsTab); !opened) {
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
    passed = SelfCheckCode(context) && passed;
    passed = SelfCheckPlatformStats(context) && passed;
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

    // Surface가 이어져 있으면 다른 입력은 쓰이지 않아 오류도 없다. 끊고 시험한 뒤 되돌린다.
    const GraphPinRef surface{input->node, pins_->OutputKey(material::MaterialOutputPin::Surface),
                              nodegraph::PinDirection::Input};
    const bool unwired = !pins_->Look(material::MaterialOutputPin::BaseColor).visible;
    if (unwired &&
        !expect(canvas_->BreakPinLinks(surface) && settle(), "the Surface link can be broken")) {
        return false;
    }

    passed = SelfCheckMissingInput(context, *input) && passed;
    passed = SelfCheckShaderErrors(context, *input) && passed;
    canvas_->ClearSelection();
    expect(!unwired || (canvas_->UndoEdit() && settle() && diagnosis_->ErrorCount() == 0),
           "one undo restores the Surface link");
    return passed;
}

bool MaterialEditorWindow::SelfCheckMissingInput(const PanelSelfCheckContext& context,
                                                 const GraphPinRef& input) noexcept {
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
    const GraphPinRef pins[] = {input};
    canvas_->ClearSelection();
    if (!expect(AddNodeFromMenu(pins, MaterialStatsSelfCheckNode) &&
                    canvas_->Selection().Count() == 1,
                "a node without its input can be wired to the result node")) {
        return false;
    }

    ui::Application* app = ui::Application::Find(*canvas_);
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
               (!context.capture.IsBound() || context.capture.Execute(MaterialStatsErrorsCapture)),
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

bool MaterialEditorWindow::SelfCheckShaderErrors(const PanelSelfCheckContext& context,
                                                 const GraphPinRef& input) noexcept {
    bool passed = true;
    const auto expect = [&passed](bool condition, StringView what) noexcept {
        if (!condition) {
            Log::Error(LogEditorMaterial, "Material shader error self check failed: {Check}", what);
            passed = false;
        }

        return condition;
    };
    const GraphPinRef pins[] = {input};
    canvas_->ClearSelection();
    if (!expect(AddNodeFromMenu(pins, MaterialStatsSelfCheckCustom) &&
                    canvas_->Selection().Count() == 1,
                "a Custom node can be wired to the result node")) {
        return false;
    }

    const Guid node = *canvas_->Selection().begin();
    FlushDetails();
    const ObjectHandle target =
        NodeDetails()->Targets().Size() == 1 ? NodeDetails()->Targets()[0] : ObjectHandle{};
    EditDocument& document = NodeDetails()->Document();
    ObjectRegistry& objects = document.History().Registry();
    PropertyPathBuffer path;
    FieldValue value(allocator_);
    value.kind = ValueKind::Utf8String;
    CommandHeader header;
    header.document = document.Id();
    header.expectedRevision = AnyRevision;
    const ObjectHandle targets[] = {target};
    const bool written =
        !target.IsNull() && value.string.TryAssign(MaterialStatsSelfCheckBadCode).IsOk() &&
        ParsePropertyPath(objects, objects.OwnerAccess(), target, MaterialStatsSelfCheckCode,
                          path) &&
        NodeDetails()->Commands().SetProperty(header, targets, path.View(), value).IsSuccess();
    expect(written, "the Custom code can be changed in Details");
    if (written) {
        NodeDetails()->Flush();
        Update();
        expect(diagnosis_->ErrorCount() == 0,
               "wrong Custom code is not an error before its shaders are compiled");
        const double frequency = static_cast<double>(platform::MonotonicTickFrequency());
        const uint64 start = platform::MonotonicTicks();
        bool waiting = true;
        while (waiting && diagnosis_->ErrorCount() == 0) {
            const double elapsed =
                static_cast<double>(platform::MonotonicTicks() - start) / frequency;
            waiting = elapsed <= MaterialStatsShaderErrorSeconds && context.drawFrames.Execute();
            Update();
        }

        // 표지는 그릴 때 노드에 붙는다. 마지막 Update가 오류를 찾았으면 아직 그리지 않았다.
        const bool drawn = context.drawFrames.Execute();
        const GraphNodeElement* element = canvas_->FindNodeElement(node);
        expect(drawn && diagnosis_->ErrorCount() != 0 && !diagnosis_->Statistics() &&
                   element != nullptr && element->Content().marked,
               "a shader compile error is an error in the list and on the Custom node");
        expect(!context.capture.IsBound() ||
                   context.capture.Execute(MaterialStatsShaderErrorCapture),
               "the shader error can be captured");
        passed = SelfCheckCodeError(context) && passed;
        passed = SelfCheckPlatformErrors(context) && passed;
        expect(canvas_->UndoEdit(), "the Custom code change is one undo step");
    }

    canvas_->ClearSelection();
    const bool removed = canvas_->UndoEdit();
    Update();
    expect(removed && diagnosis_->ErrorCount() == 0 && diagnosis_->Statistics() &&
               context.drawFrames.Execute(),
           "undoing the Custom node removes the shader error");
    return passed;
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
