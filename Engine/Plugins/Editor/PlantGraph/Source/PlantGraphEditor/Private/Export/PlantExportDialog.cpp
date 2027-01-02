#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "PlantExportDialog.h"

#include "../PlantGraphEditorLog.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <Localization/Loc.h>
#include <ToolElements/Dialogs/CustomDialog.h>
#include <ToolElements/Dialogs/CustomDialogButton.h>
#include <ToolElements/Dialogs/CustomDialogButtonRole.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiFramework/Layout/VerticalStack.h>
#include <UiFramework/Text/CommonText.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiFramework/Text/TextLabel.h>

namespace rocks::plant {

namespace {

constexpr float ExportRowGap = 6.0f;
constexpr float ExportListHeight = 420.0f;

constexpr TextLiteral ExportTitle = Loc("PlantGraphEditor.Export.Title", "Export Plant");
constexpr TextLiteral ExportActionText = Loc("PlantGraphEditor.Export.Export", "Export");
constexpr TextLiteral ExportActionToolTip =
    Loc("PlantGraphEditor.Export.ExportToolTip", "Writes the checked assets.");
constexpr TextLiteral ExportComputingText = Loc(
    "PlantGraphEditor.Export.Computing", "Computing the plant to see what the export would write.");
constexpr TextLiteral ExportChooseText =
    Loc("PlantGraphEditor.Export.Choose", "Choose the assets to write.");
constexpr TextLiteral ExportNothingText =
    Loc("PlantGraphEditor.Export.Nothing", "No asset can be written.");
constexpr TextLiteral ExportUpToDateText =
    Loc("PlantGraphEditor.Export.UpToDate",
        "Nothing changed since the last export. Check an asset to write it again.");
constexpr TextLiteral ExportNoNodeText =
    Loc("PlantGraphEditor.Export.NoNode", "The graph has no Export node. Add one to export.");
constexpr TextLiteral ExportWritingAssetsText =
    Loc("PlantGraphEditor.Export.WritingAssets", "Writing the assets.");
constexpr TextLiteral ExportStoppingText =
    Loc("PlantGraphEditor.Export.Stopping", "Stopping after the current asset.");
constexpr TextLiteral ExportProblemsText =
    Loc("PlantGraphEditor.Export.Problems", "Some assets could not be exported.");
constexpr TextLiteral ExportErrorText =
    Loc("PlantGraphEditor.Export.Error", "The export stopped ({Error}).");
constexpr TextLiteral ExportLockedText =
    Loc("PlantGraphEditor.Export.Locked",
        "Another program is writing the project's assets. Try again when it has finished.");

bool HasFailure(Span<const PlantExportItem> items) noexcept {
    for (const PlantExportItem& item : items) {
        if (item.state == PlantExportState::Failed) {
            return true;
        }
    }

    return false;
}

} // namespace

PlantExportDialog::PlantExportDialog(Allocator& allocator) noexcept
    : allocator_(allocator), rows_(allocator) {
}

PlantExportDialog::~PlantExportDialog() noexcept {
    Release();
}

Result<void> PlantExportDialog::Open(const PlantExportDialogArgs& args,
                                     WrittenCallback&& onWritten) noexcept {
    if (args.from == nullptr || !args.shaper || args.assets == nullptr || args.session == nullptr ||
        args.graph.IsNull()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (dialog_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    shaper_ = args.shaper;
    graph_ = args.graph;
    onlyNode_ = args.onlyNode;
    auto content = MakeContent();
    if (!content) {
        return Result<void>::Failure(content.Error());
    }

    auto run = UniquePtr<PlantExportRun>::TryMake(allocator_, allocator_, *args.assets,
                                                  *args.session, args.scheduler);
    auto dialog = SharedPtr<ui::CustomDialog>::TryMake(allocator_, allocator_, shaper_);
    if (!run || !dialog) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    // 창이 이 객체를 쥐므로 단추는 세지 않는다.
    ui::CustomDialogButton buttons[] = {
        {.text = Text(ExportActionText),
         .toolTip = Text(ExportActionToolTip),
         .onClicked = Delegate<void()>::CreateLambda([this]() noexcept { Start(); }),
         .role = ui::CustomDialogButtonRole::Confirm,
         .primary = true,
         .enabled = false},
        {.text = Text(ui::CommonText::Cancel),
         .onClicked = Delegate<void()>::CreateLambda([this]() noexcept { Cancel(); }),
         .role = ui::CustomDialogButtonRole::Cancel,
         .focus = true}};
    if (auto made = dialog.Value()->Initialize(
            {.title = Text(ExportTitle),
             .content = content.Value(),
             .buttons = buttons,
             .scrollBoxMaxHeight = ExportListHeight,
             .autoCloseOnButtonPress = false,
             .canClose = Delegate<bool()>::CreateLambda([this]() noexcept { return CanClose(); })});
        !made) {
        return made;
    }

    if (auto started = run.Value()->Start(PlantExportRun::Kind::Check, graph_, {}); !started) {
        return started;
    }

    const auto closed = [self = SharedFromThis()](int32) noexcept { self->Closed(); };
    if (auto shown = dialog.Value()->Show(*args.from,
                                          ui::CustomDialog::ClosedCallback::CreateLambda(closed));
        !shown) {
        return shown;
    }

    dialog_ = Move(dialog.Value());
    run_ = Move(run.Value());
    onWritten_ = Move(onWritten);
    return Result<void>::Success();
}

Result<SharedPtr<ui::Element>> PlantExportDialog::MakeContent() noexcept {
    using Made = Result<SharedPtr<ui::Element>>;
    auto root = SharedPtr<ui::VerticalStack>::TryMake(allocator_, allocator_);
    auto list = SharedPtr<ui::VerticalStack>::TryMake(allocator_, allocator_);
    auto summary =
        ui::MakePlainLabel(allocator_, shaper_, Text(ExportComputingText), ui::NormalFontSize);
    if (!root || !list || !summary) {
        return Made::Failure(ErrorCode::OutOfMemory);
    }

    Result<void> made = root.Value()->TryAddSlot(SharedPtr<ui::Element>(summary.Value()), ui::Auto);
    if (made) {
        made = root.Value()->TryAddSlot(SharedPtr<ui::Element>(list.Value()), ui::Auto);
    }

    if (made) {
        made = root.Value()->SetSpacing(ExportRowGap * 2.0f);
    }

    if (made) {
        made = list.Value()->SetSpacing(ExportRowGap);
    }

    if (!made) {
        return Made::Failure(made.Error());
    }

    summary_ = Move(summary.Value());
    list_ = Move(list.Value());
    return Made::Success(SharedPtr<ui::Element>(root.Value()));
}

bool PlantExportDialog::IsOpen() const noexcept {
    return dialog_ && dialog_->IsOpen();
}

void PlantExportDialog::Update() noexcept {
    if (!NeedsFrames() || !run_->Update()) {
        return;
    }

    Report(ShowItems());
    if (!run_->IsRunning()) {
        // 부르는 동안 창을 그래프 창과 함께 닫아도 된다.
        const SharedPtr<PlantExportDialog> keep = SharedFromThis();
        Report(ShowEnd());
        if (isWriting_) {
            onWritten_.ExecuteIfBound(run_->Items(), run_->IsCancelled());
        }
    }
}

Result<void> PlantExportDialog::ShowItems() noexcept {
    const Span<const PlantExportItem> items = run_->Items();
    const usize current = run_->CurrentItem();
    if (run_->IsRunning() && current >= items.Size()) {
        // 계획하는 중이면 항목의 상태에 아직 뜻이 없다.
        return Result<void>::Success();
    }

    // 끝난 것은 한 번만 보인다. 다시 보이면 그사이에 사람이 바꾼 체크가 돌아간다.
    for (usize index = ended_; index < items.Size(); ++index) {
        const bool isEnded = !run_->IsRunning() || index < current;
        if (isEnded) {
            ended_ = index + 1;
        }

        const PlantExportItem& item = items[index];
        if (item.node == Guid{} || item.state == PlantExportState::NotChosen) {
            continue;
        }

        auto row = RowFor(item);
        if (!row) {
            return Result<void>::Failure(row.Error());
        }

        // 취소하면 하지 못한 것이 까닭 없는 실패로 남는다.
        const bool isLeft =
            run_->IsCancelled() && item.problem.IsEmpty() && item.state == PlantExportState::Failed;
        Result<void> shown = Result<void>::Success();
        if (isLeft || (!isEnded && index != current)) {
            shown = row.Value()->ShowWaiting();
        } else if (!isEnded) {
            shown = row.Value()->ShowBusy(!isWriting_);
        } else if (isWriting_) {
            shown = row.Value()->ShowWritten(item);
        } else {
            shown = row.Value()->ShowChecked(item);
        }

        if (!shown) {
            return shown;
        }
    }

    return Result<void>::Success();
}

Result<PlantExportRow*> PlantExportDialog::RowFor(const PlantExportItem& item) noexcept {
    using Found = Result<PlantExportRow*>;
    for (PlantExportRow& row : rows_) {
        if (row.IsFor(item)) {
            return Found::Success(&row);
        }
    }

    PlantExportRow made(allocator_, shaper_);
    const bool isWanted = onlyNode_ == Guid{} || onlyNode_ == item.node;
    if (auto built = made.Build(item, isWanted,
                                Delegate<void(ui::CheckState)>::CreateLambda(
                                    [this](ui::CheckState) noexcept { RefreshButtons(); }));
        !built) {
        return Found::Failure(built.Error());
    }

    if (auto added = rows_.TryPushBack(Move(made)); !added) {
        return Found::Failure(added.Error());
    }

    PlantExportRow& row = rows_[rows_.Size() - 1];
    if (auto added = list_->TryAddSlot(row.Root(), ui::Auto); !added) {
        (void)rows_.TryRemoveAt(rows_.Size() - 1);
        return Found::Failure(added.Error());
    }

    return Found::Success(&row);
}

Result<void> PlantExportDialog::ShowEnd() noexcept {
    RefreshButtons();
    if (run_->Error() != ErrorCode::None) {
        return ShowSummary(Text::Format(
            Text(ExportErrorText), {{"Error", Text::FromValue(ErrorCodeName(run_->Error()))}}));
    }

    if (run_->IsCancelled() || (isWriting_ && !HasFailure(run_->Items()))) {
        return IsOpen() ? dialog_->Close() : Result<void>::Success();
    }

    if (isWriting_) {
        return ShowSummary(Text(ExportProblemsText));
    }

    for (const PlantExportItem& item : run_->Items()) {
        // 노드가 없는 항목은 그래프 전체의 문제다.
        if (item.node == Guid{} && item.state == PlantExportState::Failed) {
            return ShowSummary(Text::FromValue(item.problem.View()));
        }
    }

    if (rows_.IsEmpty()) {
        return ShowSummary(Text(ExportNoNodeText));
    }

    bool canChoose = false;
    for (const PlantExportRow& row : rows_) {
        if (row.CanChoose() && !row.IsUnchanged()) {
            return ShowSummary(Text(ExportChooseText));
        }

        canChoose = canChoose || row.CanChoose();
    }

    return ShowSummary(canChoose ? Text(ExportUpToDateText) : Text(ExportNothingText));
}

Result<void> PlantExportDialog::ShowSummary(const Text& text) noexcept {
    return ui::BindPlainLabel(*summary_, shaper_, text, ui::NormalFontSize);
}

void PlantExportDialog::RefreshButtons() noexcept {
    bool canExport = false;
    for (PlantExportRow& row : rows_) {
        row.SetLocked(NeedsFrames() || isWriting_);
        canExport = canExport || row.IsChosen();
    }

    canExport = canExport && !NeedsFrames() && !isWriting_;
    Report(dialog_->SetButtonEnabled(static_cast<usize>(ExportButton), canExport));
}

void PlantExportDialog::Start() noexcept {
    if (NeedsFrames() || isWriting_) {
        return;
    }

    Array<Guid> chosen(allocator_);
    bool isForced = false;
    for (const PlantExportRow& row : rows_) {
        if (row.IsChosen()) {
            isForced = isForced || row.IsUnchanged();
            if (auto added = chosen.TryPushBack(row.Node()); !added) {
                Report(added);
                return;
            }
        }
    }

    if (chosen.IsEmpty()) {
        return;
    }

    auto started = run_->Start(PlantExportRun::Kind::Write, graph_, chosen.View(), isForced);
    if (!started) {
        Report(started.Error() == ErrorCode::Busy
                   ? ShowSummary(Text(ExportLockedText))
                   : ShowSummary(Text::Format(
                         Text(ExportErrorText),
                         {{"Error", Text::FromValue(ErrorCodeName(started.Error()))}})));
        return;
    }

    isWriting_ = true;
    ended_ = 0;
    RefreshButtons();
    for (PlantExportRow& row : rows_) {
        if (row.IsChosen()) {
            Report(row.ShowWaiting());
        }
    }

    Report(ShowSummary(Text(ExportWritingAssetsText)));
}

void PlantExportDialog::Cancel() noexcept {
    if (CanClose()) {
        Report(dialog_->Close());
    }
}

bool PlantExportDialog::CanClose() noexcept {
    if (!NeedsFrames()) {
        return true;
    }

    // 끝나면 ShowEnd가 닫는다.
    run_->Cancel();
    Report(ShowSummary(Text(ExportStoppingText)));
    return false;
}

void PlantExportDialog::Interrupt() noexcept {
    if (run_) {
        run_->Cancel();
    }
}

void PlantExportDialog::Closed() noexcept {
    if (run_) {
        run_->Cancel();
    }
}

void PlantExportDialog::Release() noexcept {
    if (run_) {
        run_->Finish();
    }

    onWritten_ = {};
    if (IsOpen()) {
        Report(dialog_->Close());
    }
}

void PlantExportDialog::Report(const Result<void>& shown) noexcept {
    if (!shown) {
        Log::Warning(LogPlantGraphEditor, "The plant export window could not be updated ({Error})",
                     ErrorCodeName(shown.Error()));
    }
}

} // namespace rocks::plant

#endif // ROCKS_WITH_EDITOR_DATA
