#include "ShellMissingObjects.h"

#include "ShellMissingPlugins.h"

#include <EditorFramework/EditorFrameworkLog.h>
#include <EditorFramework/Notifications/EditorNotifications.h>

#include <AssetDatabase/LogicalPath.h>
#include <Core/Containers/Array.h>
#include <Core/Diagnostics/Log.h>
#include <EditorBackend/WorldEditing/EditorLevelSession.h>
#include <Localization/Loc.h>
#include <ToolElements/Dialogs/CustomDialog.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiFramework/Layout/VerticalStack.h>
#include <UiFramework/Notifications/NotificationInfo.h>
#include <UiFramework/Notifications/NotificationItem.h>
#include <UiFramework/Text/CommonText.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiFramework/Text/TextLabel.h>
#include <UiFramework/Text/TextShaper.h>

namespace rocks::editor {

namespace {

constexpr TextLiteral NoticeText =
    Loc("Shell.MissingObjects.Notice",
        "{Level} opened without {Count, plural, one {# object} other {# objects}}");
constexpr TextLiteral NoticeDetailText =
    Loc("Shell.MissingObjects.NoticeDetail",
        "Their types are not available. The level is read-only until they are removed.");
constexpr TextLiteral NoticeRemoveText =
    Loc("Shell.MissingObjects.NoticeRemove", "Remove Missing Objects...");
constexpr TextLiteral NoticeDismissText = Loc("Shell.MissingObjects.NoticeDismiss", "Dismiss");
constexpr TextLiteral QuestionTitleText =
    Loc("Shell.MissingObjects.Title", "Remove Missing Objects");
constexpr TextLiteral QuestionText =
    Loc("Shell.MissingObjects.Question",
        "{Level} opened without {Count, plural, one {# object} other {# objects}} because their "
        "types are not available. If you remove them, the next save deletes them from the level "
        "file. Objects that were attached to them stay in the level and may move.");
constexpr TextLiteral QuestionPluginsText =
    Loc("Shell.MissingObjects.Plugins", "To keep them, cancel and bring back their plugins:");
constexpr TextLiteral QuestionRemoveText = Loc("Shell.MissingObjects.Remove", "Remove Objects");
constexpr TextLiteral QuestionRemoveToolTip =
    Loc("Shell.MissingObjects.RemoveToolTip",
        "Make the level editable without the missing objects. The file changes when you save.");
constexpr TextLiteral QuestionCancelToolTip =
    Loc("Shell.MissingObjects.CancelToolTip",
        "Leave the level read-only, so the objects stay in its file");
constexpr TextLiteral FailedText =
    Loc("Shell.MissingObjects.Failed", "The missing objects could not be removed ({Error})");

// 물음 본문의 폭과 문단 사이 간격이다.
constexpr float QuestionWidth = 512.0f;
constexpr float QuestionParagraphGap = 8.0f;

} // namespace

ShellMissingObjects::ShellMissingObjects(Allocator& allocator, EditorLevelSession& session,
                                         ShellMissingPlugins& plugins,
                                         EditorNotifications& notifications,
                                         SharedPtr<ui::TextShaper> shaper) noexcept
    : allocator_(allocator), session_(session), plugins_(plugins), notifications_(notifications),
      shaper_(Move(shaper)) {
}

ShellMissingObjects::~ShellMissingObjects() noexcept {
    if (started_) {
        session_.RemoveListener(*this);
    }

    DetachWindow();
    HideNotice();
}

Result<void> ShellMissingObjects::Start() noexcept {
    auto added = session_.AddListener(*this);
    started_ = started_ || added.IsOk();
    return added;
}

void ShellMissingObjects::AttachWindow(const SharedPtr<ui::Element>& anchor) noexcept {
    anchor_ = anchor;
}

void ShellMissingObjects::DetachWindow() noexcept {
    CloseQuestion();
    anchor_.Reset();
}

ui::CustomDialog* ShellMissingObjects::Dialog() const noexcept {
    return prompt_ && prompt_->IsOpen() ? prompt_.Get() : nullptr;
}

SharedPtr<ui::NotificationItem> ShellMissingObjects::Notice() const noexcept {
    SharedPtr<ui::NotificationItem> item = notice_.Lock();
    return item && !item->IsFadingOut() ? item : SharedPtr<ui::NotificationItem>();
}

void ShellMissingObjects::OnLevelChanged(EditorLevelSession&) noexcept {
    HideNotice();
    if (session_.CanRemoveSkippedObjects()) {
        ShowNotice();
    }
}

void ShellMissingObjects::OnLevelClosing(EditorLevelSession&) noexcept {
    CloseQuestion();
    HideNotice();
}

uint64 ShellMissingObjects::MissingCount() const noexcept {
    const LevelOpenResult& opened = session_.OpenResult();
    return uint64{opened.skippedObjects} + opened.skippedRecords;
}

Result<void> ShellMissingObjects::LevelName(String& out) const noexcept {
    String path(allocator_);
    if (!session_.LevelPath(path)) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    auto parsed = ParseLogicalPath(allocator_, path.View());
    return parsed ? out.TryAssign(parsed.Value().Name()) : Result<void>::Failure(parsed.Error());
}

void ShellMissingObjects::ShowNotice() noexcept {
    String name(allocator_);
    ui::NotificationInfo info(allocator_);
    Result<void> built = LevelName(name);
    if (built) {
        info.text = Text::Format(
            NoticeText, {{"Level", Text::FromValue(name.View())}, {"Count", MissingCount()}});
        info.subText = Text(NoticeDetailText);
        info.defaultState = ui::NotificationCompletionState::Fail;
        // 단추를 누르거나 레벨을 닫을 때까지 남는다.
        info.fireAndForget = false;
        ShellMissingObjects* self = this;
        // Ask가 실패의 까닭을 로그에 남긴다.
        built = info.buttons.TryPushBack(ui::NotificationButtonInfo{
            .text = Text(NoticeRemoveText),
            .onClicked = Delegate<void()>::CreateLambda([self]() noexcept { (void)self->Ask(); }),
            .visibleIn = ui::NotificationCompletionState::Fail});
        if (built) {
            built = info.buttons.TryPushBack(ui::NotificationButtonInfo{
                .text = Text(NoticeDismissText),
                .onClicked =
                    Delegate<void()>::CreateLambda([self]() noexcept { self->HideNotice(); }),
                .visibleIn = ui::NotificationCompletionState::Fail});
        }
    }

    if (!built) {
        Log::Warning(LogEditorFramework,
                     "The notification about the objects missing from the level could not be made "
                     "({Error})",
                     ErrorCodeName(built.Error()));
        return;
    }

    // 더하지 못한 까닭은 Add가 Warning으로 남긴다.
    if (auto added = notifications_.Add(Move(info)); added) {
        notice_ = added.Value();
    }
}

void ShellMissingObjects::HideNotice() noexcept {
    if (const SharedPtr<ui::NotificationItem> shown = Notice(); shown) {
        shown->Fadeout();
    }

    notice_.Reset();
}

void ShellMissingObjects::CloseQuestion() noexcept {
    if (Dialog() != nullptr) {
        (void)prompt_->Close();
    }

    prompt_.Reset();
}

Result<void> ShellMissingObjects::Ask() noexcept {
    if (Dialog() != nullptr) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    if (!anchor_ || !session_.CanRemoveSkippedObjects()) {
        Log::Warning(LogEditorFramework,
                     "The missing objects of the level cannot be removed now: there is no window "
                     "to ask in, or the level is read-only for another reason");
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    auto content = BuildContent();
    Result<void> shown = content ? Result<void>::Success() : Result<void>::Failure(content.Error());
    if (shown) {
        auto dialog = SharedPtr<ui::CustomDialog>::TryMake(allocator_, allocator_, shaper_);
        if (dialog) {
            prompt_ = Move(dialog.Value());
        } else {
            shown = Result<void>::Failure(dialog.Error());
        }
    }

    if (shown) {
        // 순서는 MissingObjectsButton이다. 객체를 잃는 쪽이 기본이 되지 않게 취소가 초점을 받는다.
        ui::CustomDialogButton buttons[] = {
            {.text = QuestionRemoveText, .toolTip = QuestionRemoveToolTip},
            {.text = ui::CommonText::Cancel,
             .toolTip = QuestionCancelToolTip,
             .role = ui::CustomDialogButtonRole::Cancel,
             .primary = true,
             .focus = true}};
        shown = prompt_->Initialize(
            {.title = QuestionTitleText, .content = content.Value(), .buttons = buttons});
    }

    if (shown) {
        ShellMissingObjects* self = this;
        shown = prompt_->Show(*anchor_,
                              ui::CustomDialog::ClosedCallback::CreateLambda(
                                  [self](int32 result) noexcept { self->HandleClosed(result); }));
    }

    if (!shown) {
        Log::Error(LogEditorFramework,
                   "The question about removing the missing objects could not be shown ({Error})",
                   ErrorCodeName(shown.Error()));
        prompt_.Reset();
    }

    return shown;
}

void ShellMissingObjects::HandleClosed(int32 result) noexcept {
    if (result != static_cast<int32>(MissingObjectsButton::Remove)) {
        return;
    }

    if (auto removed = session_.RemoveSkippedObjects(); !removed) {
        ReportFailure(removed.Error());
        return;
    }

    HideNotice();
}

void ShellMissingObjects::ReportFailure(ErrorCode error) noexcept {
    Log::Error(LogEditorFramework, "The missing objects could not be removed ({Error})",
               ErrorCodeName(error));
    ui::NotificationInfo info(allocator_);
    info.text = Text::Format(FailedText, {{"Error", Text::FromValue(ErrorCodeName(error))}});
    info.defaultState = ui::NotificationCompletionState::Fail;
    (void)notifications_.Add(Move(info));
}

Result<SharedPtr<ui::Element>> ShellMissingObjects::BuildContent() const noexcept {
    using Built = Result<SharedPtr<ui::Element>>;
    String name(allocator_);
    Array<MissingPlugin> found(allocator_);
    Result<void> built = LevelName(name);
    if (built) {
        built = plugins_.Collect(session_.SkippedTypes(), found);
    }

    auto column = SharedPtr<ui::VerticalStack>::TryMake(allocator_, allocator_);
    if (built && !column) {
        built = Result<void>::Failure(column.Error());
    }

    if (built) {
        built = AddParagraph(*column.Value(),
                             Text::Format(QuestionText, {{"Level", Text::FromValue(name.View())},
                                                         {"Count", MissingCount()}}),
                             0);
    }

    if (built && !found.IsEmpty()) {
        built = AddParagraph(*column.Value(), Text(QuestionPluginsText), QuestionParagraphGap);
    }

    for (usize at = 0; built && at < found.Size(); ++at) {
        built = AddParagraph(*column.Value(), plugins_.LevelText(name.View(), found[at]),
                             QuestionParagraphGap);
    }

    return built ? Built::Success(Move(column.Value())) : Built::Failure(built.Error());
}

Result<void> ShellMissingObjects::AddParagraph(ui::VerticalStack& column, const Text& text,
                                               float before) const noexcept {
    auto label = ui::MakePlainLabel(allocator_, shaper_, text, ui::NormalFontSize);
    if (!label) {
        return Result<void>::Failure(label.Error());
    }

    if (auto wrapped = label.Value()->SetWrapping(QuestionWidth, text::TextAlignment::Left);
        !wrapped) {
        return wrapped;
    }

    ui::StackSlot slot = ui::Auto;
    slot.before = before;
    return column.TryAddSlot(label.Value(), slot);
}

} // namespace rocks::editor
