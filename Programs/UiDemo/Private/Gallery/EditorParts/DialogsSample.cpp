#include "DialogsSample.h"

#include "../../DemoLog.h"

#include <Core/Diagnostics/Log.h>
#include <Localization/Loc.h>
#include <UiCore/Styles/CoreIcons.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiFramework/Layout/HorizontalStack.h>
#include <UiFramework/Layout/SizeBox.h>
#include <UiFramework/Layout/VerticalStack.h>
#include <UiFramework/Text/PlainLabel.h>

namespace rocks::ui::gallery {

namespace {

constexpr float DialogsSampleGap = 6.0f;
constexpr usize DialogsSampleButtonCount = 5;
// 체크 목록 대화상자의 목록 크기다.
constexpr Vec2 DialogsCheckListSize{260.0f, 140.0f};
// 체크 목록 견본 항목이다.
constexpr StringView DialogsCheckListItems[] = {"Rock_Granite", "Rock_Basalt", "Rock_Marble",
                                                "Rock_Slate"};

StringView ReturnTypeName(AppReturnType value) noexcept {
    switch (value) {
    case AppReturnType::No:
        return "No";
    case AppReturnType::Yes:
        return "Yes";
    case AppReturnType::YesAll:
        return "Yes All";
    case AppReturnType::NoAll:
        return "No All";
    case AppReturnType::Cancel:
        return "Cancel";
    case AppReturnType::Ok:
        return "OK";
    case AppReturnType::Retry:
        return "Retry";
    case AppReturnType::Continue:
        return "Continue";
    }

    return "?";
}

} // namespace

DialogsSample::DialogsSample(GalleryContext& context, SharedPtr<TextShaper> shaper,
                             Platform platform) noexcept
    : context_(context), shaper_(Move(shaper)), platform_(platform),
      statusText_(context.allocator) {
}

Result<void> DialogsSample::Build(GalleryGrid& grid) noexcept {
    if (status_ || !shaper_) {
        return Result<void>::Failure(status_ ? ErrorCode::AlreadyExists : ErrorCode::NotReady);
    }

    Allocator& allocator = context_.allocator;
    auto info = MakeTextButton(context_, "Message Info", DefaultButtonStyle());
    auto warning = MakeTextButton(context_, "Message Warning", DefaultButtonStyle());
    auto error = MakeTextButton(context_, "Message Error", DefaultButtonStyle());
    auto custom = MakeTextButton(context_, "Custom", DefaultButtonStyle());
    auto checkList = MakeTextButton(context_, "Check List", DefaultButtonStyle());
    auto status = MakePlainLabel(allocator, *shaper_, "Last result: (none)", SmallFontSize);
    auto row = SharedPtr<HorizontalStack>::TryMake(allocator, allocator);
    auto column = SharedPtr<VerticalStack>::TryMake(allocator, allocator);
    if (!info || !warning || !error || !custom || !checkList || !status || !row || !column) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    DialogsSample* self = this;
    info.Value()->SetOnClicked(Delegate<void()>::CreateLambda([self]() noexcept {
        self->ShowMessage(AppMessageType::Ok, AppMessageCategory::Info,
                          Loc("Gallery.Dialogs.InfoMessage", "The asset was saved."));
    }));
    warning.Value()->SetOnClicked(Delegate<void()>::CreateLambda([self]() noexcept {
        self->ShowMessage(
            AppMessageType::YesNoCancel, AppMessageCategory::Warning,
            Loc("Gallery.Dialogs.WarningMessage", "Save changes to Rock_Granite before closing?"));
    }));
    error.Value()->SetOnClicked(Delegate<void()>::CreateLambda([self]() noexcept {
        self->ShowMessage(
            AppMessageType::YesNoYesAllNoAll, AppMessageCategory::Error,
            Loc("Gallery.Dialogs.ErrorMessage", "Rock_Basalt is read-only. Overwrite it anyway?"));
    }));
    custom.Value()->SetOnClicked(
        Delegate<void()>::CreateLambda([self]() noexcept { self->ShowCustom(); }));
    checkList.Value()->SetOnClicked(
        Delegate<void()>::CreateLambda([self]() noexcept { self->ShowCheckList(); }));
    const SharedPtr<Button> buttons[DialogsSampleButtonCount] = {
        info.Value(), warning.Value(), error.Value(), custom.Value(), checkList.Value()};
    Result<void> built = Result<void>::Success();
    for (usize i = 0; built && i < DialogsSampleButtonCount; ++i) {
        built = row.Value()->TryAddSlot(
            buttons[i], {.after = i + 1 < DialogsSampleButtonCount ? DialogsSampleGap : 0});
    }

    StackPanel::SlotArgs slots[] = {
        {.align = StackAlignment::Start, .content = row.Value()},
        {.padding = DialogsSampleGap, .align = StackAlignment::Start, .content = status.Value()}};
    if (built) {
        built = column.Value()->Construct({.slots = slots});
    }

    if (!built) {
        return built;
    }

    status.Value()->SetColor(LabelColor);
    messageInfo_ = info.Value();
    messageWarning_ = warning.Value();
    messageError_ = error.Value();
    custom_ = custom.Value();
    checkList_ = checkList.Value();
    status_ = status.Value();
    grid.AddRow("Dialogs", "MessageDialog + CustomDialog + CheckBoxList (modal windows)",
                column.Value());
    return Result<void>::Success();
}

void DialogsSample::SetStatus(StringView text) noexcept {
    auto shaped = statusText_.TryAssign(text);
    if (shaped) {
        auto line = TryFormat(context_.allocator, "Last result: {}", text);
        shaped = line ? ShapePlainLabel(context_.allocator, *shaper_, *status_, line.Value().View(),
                                        SmallFontSize)
                      : Result<void>::Failure(line.Error());
    }

    if (!shaped) {
        Log::Warning(LogUiDemo, "The dialog status could not be updated: {Error}",
                     ErrorCodeName(shaped.Error()));
    }
}

void DialogsSample::Opened(const SharedPtr<CustomDialog>& dialog,
                           const Result<void>& shown) noexcept {
    if (!shown) {
        Log::Warning(LogUiDemo, "The dialog could not open: {Error}", ErrorCodeName(shown.Error()));
        SetStatus("(the dialog could not open)");
        return;
    }

    lastDialog_ = dialog;
}

Result<SharedPtr<MessageDialog>> DialogsSample::MakeMessage(AppMessageType type,
                                                            AppMessageCategory category,
                                                            Text message) noexcept {
    Allocator& allocator = context_.allocator;
    auto dialog = SharedPtr<MessageDialog>::TryMake(allocator, allocator, shaper_, platform_);
    if (!dialog) {
        return Result<SharedPtr<MessageDialog>>::Failure(dialog.Error());
    }

    auto ready =
        dialog.Value()->Initialize({.category = category,
                                    .type = type,
                                    .message = Move(message),
                                    .title = Loc("Gallery.Dialogs.MessageTitle", "Message")});
    return ready ? Result<SharedPtr<MessageDialog>>::Success(dialog.Value())
                 : Result<SharedPtr<MessageDialog>>::Failure(ready.Error());
}

Result<SharedPtr<CustomDialog>> DialogsSample::MakeCustom() noexcept {
    Allocator& allocator = context_.allocator;
    auto dialog = SharedPtr<CustomDialog>::TryMake(allocator, allocator, shaper_);
    auto body = MakePlainLabel(allocator, *shaper_,
                               "Rock_Granite has unsaved changes. Save them before closing?",
                               NormalFontSize);
    if (!dialog || !body) {
        return Result<SharedPtr<CustomDialog>>::Failure(ErrorCode::OutOfMemory);
    }

    CustomDialogButton buttons[] = {
        {.text = Loc("Gallery.Dialogs.Save", "Save"),
         .role = CustomDialogButtonRole::Confirm,
         .primary = true},
        {.text = Loc("Gallery.Dialogs.DontSave", "Don't Save")},
        {.text = Loc("Gallery.Dialogs.Cancel", "Cancel"), .role = CustomDialogButtonRole::Cancel}};
    auto ready =
        dialog.Value()->Initialize({.title = Loc("Gallery.Dialogs.CustomTitle", "Save Changes"),
                                    .content = body.Value(),
                                    .buttons = buttons,
                                    .icon = icons::Warning,
                                    .iconColor = ThemeSlot::Warning});
    return ready ? Result<SharedPtr<CustomDialog>>::Success(dialog.Value())
                 : Result<SharedPtr<CustomDialog>>::Failure(ready.Error());
}

Result<SharedPtr<CustomDialog>>
DialogsSample::MakeCheckList(SharedPtr<CheckBoxList>& list) noexcept {
    Allocator& allocator = context_.allocator;
    auto dialog = SharedPtr<CustomDialog>::TryMake(allocator, allocator, shaper_);
    auto made = SharedPtr<CheckBoxList>::TryMake(allocator, allocator, shaper_);
    auto box = SharedPtr<SizeBox>::TryMake(allocator, allocator);
    if (!dialog || !made || !box) {
        return Result<SharedPtr<CustomDialog>>::Failure(ErrorCode::OutOfMemory);
    }

    auto ready = made.Value()->Initialize(
        {.itemHeaderLabel = Loc("Gallery.Dialogs.CheckListHeader", "Assets to delete")});
    bool checkedItem = true;
    for (StringView name : DialogsCheckListItems) {
        if (!ready) {
            break;
        }

        auto added = made.Value()->AddItem(Text::FromValue(name), checkedItem);
        ready = added ? Result<void>::Success() : Result<void>::Failure(added.Error());
        checkedItem = !checkedItem;
    }

    if (ready) {
        ready = box.Value()->SetWidthOverride(DialogsCheckListSize.x);
    }

    if (ready) {
        ready = box.Value()->SetHeightOverride(DialogsCheckListSize.y);
    }

    if (ready) {
        ready = box.Value()->TryAddChild(made.Value());
    }

    CustomDialogButton buttons[] = {
        {.text = Loc("Gallery.Dialogs.Ok", "OK"),
         .role = CustomDialogButtonRole::Confirm,
         .primary = true},
        {.text = Loc("Gallery.Dialogs.Cancel", "Cancel"), .role = CustomDialogButtonRole::Cancel}};
    if (ready) {
        // 목록이 제 높이를 가지므로 스크롤 상자로 감싸지 않는다.
        ready = dialog.Value()->Initialize(
            {.title = Loc("Gallery.Dialogs.CheckListTitle", "Delete Assets"),
             .content = box.Value(),
             .buttons = buttons,
             .useScrollBox = false});
    }

    if (!ready) {
        return Result<SharedPtr<CustomDialog>>::Failure(ready.Error());
    }

    list = made.Value();
    return Result<SharedPtr<CustomDialog>>::Success(dialog.Value());
}

Result<SharedPtr<CustomDialog>> DialogsSample::MakeSnapshotDialog(DialogsSnapshot which) noexcept {
    switch (which) {
    case DialogsSnapshot::Message: {
        auto message = MakeMessage(
            AppMessageType::YesNoYesAllNoAllCancel, AppMessageCategory::Error,
            Loc("Gallery.Dialogs.ErrorMessage", "Rock_Basalt is read-only. Overwrite it anyway?"));
        return message ? Result<SharedPtr<CustomDialog>>::Success(message.Value())
                       : Result<SharedPtr<CustomDialog>>::Failure(message.Error());
    }
    case DialogsSnapshot::Custom:
        return MakeCustom();
    case DialogsSnapshot::CheckList: {
        SharedPtr<CheckBoxList> list;
        return MakeCheckList(list);
    }
    }

    return Result<SharedPtr<CustomDialog>>::Failure(ErrorCode::InvalidArgument);
}

void DialogsSample::ShowMessage(AppMessageType type, AppMessageCategory category,
                                Text message) noexcept {
    auto dialog = MakeMessage(type, category, Move(message));
    if (!dialog) {
        Opened({}, Result<void>::Failure(dialog.Error()));
        return;
    }

    DialogsSample* self = this;
    auto shown = dialog.Value()->Show(
        *messageInfo_,
        MessageDialog::ResultCallback::CreateLambda([self](AppReturnType result) noexcept {
            auto line = TryFormat(self->context_.allocator, "Message: {}", ReturnTypeName(result));
            self->SetStatus(line ? line.Value().View() : StringView{"Message"});
        }));
    Opened(dialog.Value(), shown);
}

void DialogsSample::ShowCustom() noexcept {
    auto dialog = MakeCustom();
    if (!dialog) {
        Opened({}, Result<void>::Failure(dialog.Error()));
        return;
    }

    DialogsSample* self = this;
    auto shown = dialog.Value()->Show(
        *custom_, CustomDialog::ClosedCallback::CreateLambda([self](int32 result) noexcept {
            constexpr StringView names[] = {"Save", "Don't Save", "Cancel"};
            constexpr int32 nameCount = static_cast<int32>(sizeof(names) / sizeof(names[0]));
            const StringView name =
                result >= 0 && result < nameCount ? names[result] : StringView{"Closed"};
            auto line = TryFormat(self->context_.allocator, "Custom: {}", name);
            self->SetStatus(line ? line.Value().View() : StringView{"Custom"});
        }));
    Opened(dialog.Value(), shown);
}

void DialogsSample::ShowCheckList() noexcept {
    SharedPtr<CheckBoxList> list;
    auto dialog = MakeCheckList(list);
    if (!dialog) {
        Opened({}, Result<void>::Failure(dialog.Error()));
        return;
    }

    DialogsSample* self = this;
    CheckBoxList* checks = list.Get();
    auto shown = dialog.Value()->Show(
        *checkList_,
        CustomDialog::ClosedCallback::CreateLambda([self, checks](int32 result) noexcept {
            if (result != 0) {
                self->SetStatus("Check List: Cancel");
                return;
            }

            usize checked = 0;
            for (usize i = 0; i < checks->Count(); ++i) {
                checked += checks->IsItemChecked(i) ? 1 : 0;
            }

            auto line = TryFormat(self->context_.allocator, "Check List: OK ({} of {} checked)",
                                  checked, checks->Count());
            self->SetStatus(line ? line.Value().View() : StringView{"Check List"});
        }));
    if (shown) {
        lastCheckList_ = list;
    }

    Opened(dialog.Value(), shown);
}

Button* DialogsSample::MessageInfoButton() const noexcept {
    return messageInfo_.Get();
}

Button* DialogsSample::MessageWarningButton() const noexcept {
    return messageWarning_.Get();
}

Button* DialogsSample::MessageErrorButton() const noexcept {
    return messageError_.Get();
}

Button* DialogsSample::CustomButton() const noexcept {
    return custom_.Get();
}

Button* DialogsSample::CheckListButton() const noexcept {
    return checkList_.Get();
}

CustomDialog* DialogsSample::LastDialog() const noexcept {
    return lastDialog_.Get();
}

CheckBoxList* DialogsSample::CheckList() const noexcept {
    return lastCheckList_.Get();
}

StringView DialogsSample::Status() const noexcept {
    return statusText_.View();
}

} // namespace rocks::ui::gallery
