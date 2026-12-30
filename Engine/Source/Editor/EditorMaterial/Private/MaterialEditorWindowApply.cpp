#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "MaterialEditorWindow.h"

#include "Apply/MaterialApplyFlow.h"
#include "Apply/MaterialDraftValues.h"
#include "Apply/MaterialInstanceApplyErrors.h"
#include "EditorMaterialLog.h"
#include "Functions/MaterialFunctionPreviewWriter.h"
#include "MaterialDiagnosis.h"
#include "NodeTitles/MaterialAssetTitles.h"
#include "Preview/MaterialPreview.h"

#include <AssetDatabase/AssetIndex.h>
#include <AssetDatabase/AssetService.h>
#include <AssetDatabase/EditorPackageSet.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <Core/Text/StringBuilder.h>
#include <EditorBackend/AssetEditing/EditorAssetSession.h>
#include <EditorBackend/Documents/EditDocument.h>
#include <EditorFramework/Shell/PanelSelfCheckContext.h>
#include <EditorFramework/Shell/ShellAppliedEdits.h>
#include <EditorMaterial/MaterialEditorIds.h>
#include <GraphView/GraphCanvas.h>
#include <GraphView/GraphSessionModel.h>
#include <Material/EngineMaterialIds.h>
#include <UiFramework/Application/Commands.h>

// 머티리얼 편집기 창의 적용한 상태다(Docs/Design/MaterialEditor 12.4절).
namespace rocks::editor {

namespace {

// 오류 한 줄의 상한이다(byte).
constexpr usize MaterialApplyLineBytes = 512;
constexpr StringView MaterialApplySelfCheckNode = "Constant3";
constexpr StringView MaterialApplyPendingCapture = "MaterialApplyPending.ppm";
constexpr StringView MaterialApplyLiveOffCapture = "MaterialApplyLiveOff.ppm";

} // namespace

Result<void> MaterialEditorWindow::BuildApply(const MaterialEditorWindowArgs& args) noexcept {
    auto flow = SharedPtr<MaterialApplyFlow>::TryMake(allocator_, allocator_);
    if (!flow) {
        return Result<void>::Failure(flow.Error());
    }

    apply_ = Move(flow.Value());
    return apply_->Start(
        {.edits = args.editor->appliedEdits,
         .material = asset_,
         .subject =
             IsFunctionWindow() ? MaterialApplySubject::Function : MaterialApplySubject::Material,
         .writer = IsFunctionWindow() ? MakeMaterialFunctionPreviewWriter(args.editor->appliedEdits)
                                      : AssetPreviewWriter(),
         .isEngineFallback = asset_ == EngineDefaultSurfaceMaterialId,
         .preferences = args.preferences,
         .shaper = args.editor->details.shaper,
         .anchor = WeakPtr<ui::Element>(SharedPtr<ui::Element>(canvas_)),
         .readErrors = MaterialApplyFlow::ReadErrors::CreateLambda(
             [this](MaterialApplyErrors& out) noexcept { return ReadApplyErrors(out); }),
         .readRefusal = callGuard_ ? Delegate<Result<Optional<Text>>()>::CreateLambda(
                                         [this]() noexcept { return ReadCallRefusal(); })
                                   : Delegate<Result<Optional<Text>>()>(),
         .readName = Delegate<Result<void>(String&)>::CreateLambda(
             [this](String& out) noexcept { return ReadAssetName(out); })});
}

Result<void> MaterialEditorWindow::BuildDraftValues(const MaterialEditorWindowArgs& args) noexcept {
    // 붙잡지 못한 창의 편집은 저절로 레벨에 간다.
    if (args.editor->appliedEdits == nullptr) {
        return Result<void>::Success();
    }

    auto values = UniquePtr<MaterialDraftValues>::TryMake(allocator_, allocator_);
    if (!values) {
        return Result<void>::Failure(values.Error());
    }

    draftValues_ = Move(values.Value());
    draftValues_->Start(asset_, *nodeCatalog_, MakeShellDraftTarget(args.editor->preview.scenes),
                        document_->Revision());
    return Result<void>::Success();
}

bool MaterialEditorWindow::DraftValuesNeedFrames() const noexcept {
    // 값을 끄는 동안에는 그 프레임이 이어진다.
    return draftValues_ && draftValues_->HasWork(document_->Revision(), false);
}

void MaterialEditorWindow::UpdateDraftValues() noexcept {
    const bool isDragging = document_->OpenDrags() != 0;
    if (!draftValues_ || !draftValues_->HasWork(document_->Revision(), isDragging)) {
        return;
    }

    if (auto read = model_->Read()) {
        draftValues_->Update(read.Value().View(), document_->Revision(), isDragging);
    } else if (read.Error() != ErrorCode::Busy) {
        // 문서를 읽지 못하는 까닭은 창이 이미 알렸다. 프레임마다 다시 읽지 않는다.
        draftValues_->Skip(document_->Revision());
    }
}

void MaterialEditorWindow::ReleaseDraftValues() noexcept {
    if (!draftValues_) {
        return;
    }

    auto read = model_ ? model_->Read() : Result<GraphViewRead>::Failure(ErrorCode::NotFound);
    if (read) {
        const nodegraph::GraphReadView view = read.Value().View();
        draftValues_->Stop(&view);
    } else {
        draftValues_->Stop(nullptr);
    }

    draftValues_.Reset();
}

Result<void> MaterialEditorWindow::ReadAssetPath(String& out) const noexcept {
    // 색인 경로가 먼저다(이름 바꾸기를 따라간다). 저장하지 않은 새 에셋은 패키지가 만든 경로를
    // 쥔다.
    if (auto entry = assets_->Service().Index().FindById(asset_); entry) {
        return out.TryAssign(entry.Value()->path.View());
    }

    const EditorPackageInfo* package = assets_->Packages().Find(asset_);
    return package != nullptr ? out.TryAssign(package->logicalPath.View())
                              : Result<void>::Failure(ErrorCode::NotFound);
}

Result<void> MaterialEditorWindow::ReadAssetName(String& out) const noexcept {
    const auto named = ReadMaterialAssetName(allocator_, assets_->Service().Index(),
                                             assets_->Packages(), asset_, out);
    if (!named) {
        return Result<void>::Failure(named.Error());
    }

    return named.Value() ? Result<void>::Success() : Result<void>::Failure(ErrorCode::NotFound);
}

Result<void> MaterialEditorWindow::ReadApplyErrors(MaterialApplyErrors& out) noexcept {
    if (!diagnosis_) {
        // 진단할 수 없는 까닭은 Stats 탭이 보이고 있다.
        return Result<void>::Success();
    }

    if (CanDiagnose()) {
        RefreshDiagnosis();
    }

    if (!diagnosed_) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    out.count = diagnosis_->ErrorCount();
    for (usize index = 0; index < out.count && index < MaterialApplyErrorLines; ++index) {
        const StringView title = diagnosis_->NodeTitle(index);
        // 셰이더 오류는 매우 길 수 있다. 넘치면 글자 경계에서 잘린다.
        char storage[MaterialApplyLineBytes];
        FixedStringBuilder text{Span<char>(storage)};
        text << title << (title.IsEmpty() ? StringView() : StringView(": "))
             << diagnosis_->Diagnostics().items[index].message.View();
        String line(allocator_);
        auto written = text.Status();
        if (written) {
            written = line.TryAssign(text.View());
        }

        if (written) {
            written = out.lines.TryPushBack(Move(line));
        }

        if (!written) {
            return written;
        }
    }

    // 함수는 인스턴스가 아니라 쓰는 머티리얼이 셰이더를 만든다(UE도 묻지 않는다).
    if (IsFunctionWindow()) {
        return Result<void>::Success();
    }

    const auto instances = ReadMaterialInstanceApplyErrors(allocator_,
                                                           {.packages = assets_->Packages(),
                                                            .index = assets_->Service().Index(),
                                                            .catalog = diagnosis_->Catalog(),
                                                            .asset = asset_,
                                                            .material = material_,
                                                            .target = diagnosis_->Target(),
                                                            .titles = titles_.Get(),
                                                            .applied = diagnosis_->Applied()},
                                                           diagnosis_->Diagnostics(), out);
    if (!instances) {
        // 머티리얼 자신의 오류는 그대로 묻는다.
        Log::Error(LogEditorMaterial,
                   "The instances of the material could not be checked before applying ({Error})",
                   ErrorCodeName(instances.Error()));
    }

    return Result<void>::Success();
}

bool MaterialEditorWindow::SelfCheckApply(const PanelSelfCheckContext& context) noexcept {
    if (!context.drawFrames.IsBound() || canvas_->Model()->IsReadOnly()) {
        return true;
    }

    bool passed = true;
    const auto expect = [&passed](bool condition, StringView what) noexcept {
        if (!condition) {
            Log::Error(LogEditorMaterial, "Material apply self check failed: {Check}", what);
            passed = false;
        }

        return condition;
    };
    const auto draw = [&]() noexcept {
        Update();
        return context.drawFrames.Execute();
    };
    const auto capture = [&](StringView name) noexcept {
        return !context.capture.IsBound() || context.capture.Execute(name);
    };
    // 앞의 검사가 편집하고 되돌렸으므로 적용한 상태로 되돌린 뒤 시작한다.
    if (!expect(apply_->ShownAsset() == MaterialPreviewAssetId(asset_) && apply_->IsLive(),
                "the preview shows its own copy of the material")) {
        return false;
    }

    apply_->Apply();
    expect(draw() && !commands_->IsEnabled(MaterialEditorApplyCommand),
           "Apply is off when nothing changed");
    const Optional<GraphPinRef> input = ResultFirstInput();
    if (!expect(input.HasValue(), "the material graph has a result node")) {
        return false;
    }

    const uint32 before = diagnosis_ ? diagnosis_->TranslationCount() : 0;
    expect(commands_->Execute(MaterialEditorLivePreviewCommand) &&
               !commands_->IsChecked(MaterialEditorLivePreviewCommand),
           "Live Update can be turned off");
    const GraphPinRef pins[] = {*input};
    canvas_->ClearSelection();
    const bool edited = AddNodeFromMenu(pins, MaterialApplySelfCheckNode) && draw();
    expect(edited && commands_->IsEnabled(MaterialEditorApplyCommand),
           "Apply is on after the graph changed");
    expect(!diagnosis_ || diagnosis_->TranslationCount() == before,
           "the graph is not checked while Live Update is off");
    expect(capture(MaterialApplyLiveOffCapture), "the window can be captured with Live Update off");
    expect(commands_->Execute(MaterialEditorLivePreviewCommand) && draw() && apply_->IsLive(),
           "Live Update can be turned on again");
    expect(capture(MaterialApplyPendingCapture), "the unapplied change can be captured");
    canvas_->ClearSelection();
    expect(edited && canvas_->UndoEdit(), "one undo removes the change");
    apply_->Apply();
    expect(draw() && !commands_->IsEnabled(MaterialEditorApplyCommand),
           "Apply is off after the changes are applied");
    return passed;
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
