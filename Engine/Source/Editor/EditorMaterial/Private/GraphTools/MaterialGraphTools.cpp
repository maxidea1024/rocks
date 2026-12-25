#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "MaterialGraphTools.h"

#include "../EditorMaterialLog.h"
#include "../MaterialNodeAssets.h"
#include "../Preview/MaterialEditorPreferences.h"
#include "MaterialUnusedNodes.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <GraphView/GraphCanvas.h>
#include <GraphView/GraphPinVisibility.h>
#include <GraphView/GraphViewModel.h>
#include <Localization/Loc.h>
#include <NodeGraph/GraphCommand.h>
#include <PlatformWindow/Clipboard.h>
#include <ToolElements/Dialogs/MessageDialog.h>

namespace rocks::editor {

namespace {

constexpr TextLiteral MaterialCleanUpTitle =
    Loc("MaterialEditor.GraphTools.CleanUpTitle", "Clean Up Unused Expressions");
constexpr TextLiteral MaterialFixSamplersTitle =
    Loc("MaterialEditor.GraphTools.FixSamplersTitle", "Fix Up Mismatched Samplers");
constexpr TextLiteral MaterialFixSamplersQuestion =
    Loc("MaterialEditor.GraphTools.FixSamplersQuestion",
        "{Count, plural, one {There is # texture sampler with the wrong sampler type for its "
        "texture. Fix it now?} other {There are # texture samplers with the wrong sampler type "
        "for their texture. Fix them now?}}");

} // namespace

MaterialGraphTools::MaterialGraphTools(Allocator& allocator) noexcept
    : allocator_(allocator), unrelated_(allocator) {
}

MaterialGraphTools::~MaterialGraphTools() noexcept {
    Stop();
}

Result<void> MaterialGraphTools::Start(Args&& args) noexcept {
    if (started_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    if (!args.canvas || args.assets == nullptr || args.catalog == nullptr ||
        args.preferences == nullptr || args.outputType.IsNone()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const Name alwaysClear[] = {args.outputType};
    if (auto following = unrelated_.Start(args.canvas, alwaysClear); !following) {
        return following;
    }

    canvas_ = WeakPtr<GraphCanvas>(args.canvas);
    assets_ = args.assets;
    catalog_ = args.catalog;
    preferences_ = args.preferences;
    shaper_ = Move(args.shaper);
    started_ = true;
    const MaterialEditorSettings& settings = preferences_->Values();
    unrelated_.SetHiding(settings.hideUnrelatedNodes);
    hidesUnconnectedPins_ = settings.hideUnconnectedPins;
    args.canvas->SetPinVisibility(hidesUnconnectedPins_ ? GraphPinVisibility::HideNoConnection
                                                        : GraphPinVisibility::All);
    return Result<void>::Success();
}

void MaterialGraphTools::Stop() noexcept {
    started_ = false;
    unrelated_.Stop();
    if (const SharedPtr<ui::MessageDialog> question = Move(question_)) {
        // 닫지 못한 까닭은 대화상자가 남긴다. 멈춘 뒤의 답은 버린다.
        (void)question->Close();
    }

    question_.Reset();
    canvas_ = {};
    assets_ = nullptr;
    catalog_ = nullptr;
    preferences_ = nullptr;
}

void MaterialGraphTools::Update() noexcept {
    if (started_) {
        unrelated_.Update();
    }
}

SharedPtr<GraphViewModel> MaterialGraphTools::EditableModel() const noexcept {
    const SharedPtr<GraphCanvas> canvas = canvas_.Lock();
    if (!started_ || !canvas || !canvas->Model() || canvas->Model()->IsReadOnly()) {
        return {};
    }

    return canvas->Model();
}

bool MaterialGraphTools::CanCleanUp() const noexcept {
    const SharedPtr<GraphViewModel> model = EditableModel();
    if (!model) {
        return false;
    }

    auto read = model->Read();
    return read && HasMaterialGraphResult(read.Value().View());
}

void MaterialGraphTools::CleanUp() noexcept {
    const SharedPtr<GraphViewModel> model = EditableModel();
    const SharedPtr<GraphCanvas> canvas = canvas_.Lock();
    if (!model || !canvas || canvas->EditBusy()) {
        return;
    }

    nodegraph::GraphCommandList list(allocator_);
    Result<usize> removed = Result<usize>::Failure(ErrorCode::NotReady);
    if (auto read = model->Read()) {
        removed = BuildMaterialCleanUp(read.Value().View(), *catalog_, allocator_, list);
    }

    if (!removed) {
        Log::Error(LogEditorMaterial, "The unused material nodes could not be found ({Error})",
                   ErrorCodeName(removed.Error()));
        return;
    }

    if (removed.Value() > 0 &&
        Execute(*model, list, Text(MaterialCleanUpTitle), "remove the unused nodes")) {
        canvas->ClearSelection();
    }
}

bool MaterialGraphTools::CanFixSamplers() const noexcept {
    return static_cast<bool>(EditableModel()) && !question_;
}

Result<usize> MaterialGraphTools::BuildSamplerFixes(GraphViewModel& model,
                                                    nodegraph::GraphCommandList& out) noexcept {
    auto read = model.Read();
    if (!read) {
        return Result<usize>::Failure(read.Error());
    }

    Array<MaterialNodeAssets::SamplerFix> fixes(allocator_);
    if (auto found = assets_->CollectSamplerFixes(read.Value().View(), fixes); !found) {
        return Result<usize>::Failure(found.Error());
    }

    for (const MaterialNodeAssets::SamplerFix& fix : fixes) {
        if (auto added = out.SetNodeProperties(fix.graph, fix.node, fix.properties.View());
            !added) {
            return Result<usize>::Failure(added.Error());
        }
    }

    return Result<usize>::Success(fixes.Size());
}

void MaterialGraphTools::FixSamplers() noexcept {
    const SharedPtr<GraphViewModel> model = EditableModel();
    if (!model || question_) {
        return;
    }

    nodegraph::GraphCommandList list(allocator_);
    const Result<usize> count = BuildSamplerFixes(*model, list);
    if (!count) {
        Log::Error(LogEditorMaterial, "The texture samplers could not be checked ({Error})",
                   ErrorCodeName(count.Error()));
        return;
    }

    if (count.Value() == 0) {
        return;
    }

    if (hook_.IsBound()) {
        if (hook_.Execute(count.Value())) {
            ApplySamplerFixes();
        }

        return;
    }

    AskFixSamplers(count.Value());
}

void MaterialGraphTools::AskFixSamplers(usize count) noexcept {
    const SharedPtr<GraphCanvas> canvas = canvas_.Lock();
    if (!canvas) {
        return;
    }

    auto dialog = SharedPtr<ui::MessageDialog>::TryMake(
        allocator_, allocator_, shaper_,
        ui::Platform{.readClipboardText = &platform::ReadClipboardText,
                     .writeClipboardText = &platform::WriteClipboardText});
    Result<void> opened =
        dialog ? dialog.Value()->Initialize(
                     {.type = ui::AppMessageType::YesNo,
                      .message = Text::Format(Text(MaterialFixSamplersQuestion),
                                              {{"Count", static_cast<uint64>(count)}})})
               : Result<void>::Failure(dialog.Error());
    if (opened) {
        opened = dialog.Value()->Show(
            *canvas, ui::MessageDialog::ResultCallback::CreateLambda(
                         [this](ui::AppReturnType answer) noexcept { AnswerFixSamplers(answer); }));
    }

    if (!opened) {
        Log::Error(LogEditorMaterial,
                   "The question about the texture samplers could not be shown ({Error})",
                   ErrorCodeName(opened.Error()));
        return;
    }

    question_ = Move(dialog.Value());
}

void MaterialGraphTools::AnswerFixSamplers(ui::AppReturnType answer) noexcept {
    if (!started_) {
        return;
    }

    question_.Reset();
    if (answer == ui::AppReturnType::Yes) {
        ApplySamplerFixes();
    }
}

void MaterialGraphTools::ApplySamplerFixes() noexcept {
    const SharedPtr<GraphViewModel> model = EditableModel();
    if (!model) {
        return;
    }

    // 묻는 동안 그래프가 바뀌었을 수 있으므로 다시 찾는다.
    nodegraph::GraphCommandList list(allocator_);
    const Result<usize> count = BuildSamplerFixes(*model, list);
    if (!count) {
        Log::Error(LogEditorMaterial, "The texture samplers could not be fixed ({Error})",
                   ErrorCodeName(count.Error()));
        return;
    }

    if (count.Value() > 0) {
        (void)Execute(*model, list, Text(MaterialFixSamplersTitle), "fix the texture samplers");
    }
}

bool MaterialGraphTools::Execute(GraphViewModel& model, const nodegraph::GraphCommandList& list,
                                 const Text& title, StringView what) noexcept {
    const GraphEditResult done = model.Execute(list, title);
    if (!done.IsSuccess()) {
        Log::Error(LogEditorMaterial,
                   "The material editor could not {Action} ({Error}, issue {Issue}, {Reason} in "
                   "command {Command})",
                   what, ErrorCodeName(done.error), static_cast<uint32>(done.issue),
                   StringView(nodegraph::GraphCommandReasonName(done.failure.reason)),
                   done.failure.command);
    }

    return done.IsSuccess();
}

void MaterialGraphTools::SetHidesUnconnectedPins(bool isHiding) noexcept {
    const SharedPtr<GraphCanvas> canvas = canvas_.Lock();
    if (!started_ || !canvas || isHiding == hidesUnconnectedPins_) {
        return;
    }

    hidesUnconnectedPins_ = isHiding;
    canvas->SetPinVisibility(isHiding ? GraphPinVisibility::HideNoConnection
                                      : GraphPinVisibility::All);
    // 저장하지 못한 까닭은 preferences가 남긴다. 이 창의 값은 바뀐다.
    (void)preferences_->SetHideUnconnectedPins(isHiding);
}

void MaterialGraphTools::SetHidesUnrelated(bool isHiding) noexcept {
    if (!started_ || isHiding == unrelated_.IsHiding()) {
        return;
    }

    unrelated_.SetHiding(isHiding);
    (void)preferences_->SetHideUnrelatedNodes(isHiding);
}

void MaterialGraphTools::SetQuestionHook(QuestionHook&& hook) noexcept {
    hook_ = Move(hook);
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
