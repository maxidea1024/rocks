#include "NotificationsSample.h"

#include "../../DemoLog.h"

#include <Core/Diagnostics/Log.h>
#include <Localization/Loc.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiFramework/Layout/HorizontalStack.h>
#include <UiFramework/Layout/VerticalStack.h>
#include <UiFramework/Notifications/NotificationList.h>
#include <UiFramework/Text/PlainLabel.h>

namespace rocks::ui::gallery {

namespace {

constexpr float NotificationsSampleGap = 6.0f;

} // namespace

NotificationsSample::NotificationsSample(GalleryContext& context,
                                         SharedPtr<TextShaper> shaper) noexcept
    : context_(context), shaper_(Move(shaper)), statusText_(context.allocator) {
}

Result<void> NotificationsSample::Build(GalleryGrid& grid) noexcept {
    if (status_ || !shaper_) {
        return Result<void>::Failure(status_ ? ErrorCode::AlreadyExists : ErrorCode::NotReady);
    }

    Allocator& allocator = context_.allocator;
    auto info = MakeTextButton(context_, "Info", DefaultButtonStyle());
    auto pending = MakeTextButton(context_, "Pending", DefaultButtonStyle());
    auto details = MakeTextButton(context_, "Details", DefaultButtonStyle());
    auto manual = MakeTextButton(context_, "Manual", DefaultButtonStyle());
    auto status =
        MakePlainLabel(allocator, shaper_, Text::FromValue("Last event: (none)"), SmallFontSize);
    auto row = SharedPtr<HorizontalStack>::TryMake(allocator, allocator);
    auto column = SharedPtr<VerticalStack>::TryMake(allocator, allocator);
    if (!info || !pending || !details || !manual || !status || !row || !column) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    NotificationsSample* self = this;
    info.Value()->SetOnClicked(
        Delegate<void()>::CreateLambda([self]() noexcept { self->ShowInfo(); }));
    pending.Value()->SetOnClicked(
        Delegate<void()>::CreateLambda([self]() noexcept { self->ShowPending(); }));
    details.Value()->SetOnClicked(
        Delegate<void()>::CreateLambda([self]() noexcept { self->ShowDetails(); }));
    manual.Value()->SetOnClicked(
        Delegate<void()>::CreateLambda([self]() noexcept { self->ShowManual(); }));
    const SharedPtr<Button> buttons[] = {info.Value(), pending.Value(), details.Value(),
                                         manual.Value()};
    Result<void> built = Result<void>::Success();
    for (usize i = 0; built && i < 4; ++i) {
        built =
            row.Value()->TryAddSlot(buttons[i], {.after = i + 1 < 4 ? NotificationsSampleGap : 0});
    }

    StackPanel::SlotArgs slots[] = {{.align = StackAlignment::Start, .content = row.Value()},
                                    {.padding = NotificationsSampleGap,
                                     .align = StackAlignment::Start,
                                     .content = status.Value()}};
    if (built) {
        built = column.Value()->Construct({.slots = slots});
    }

    if (!built) {
        return built;
    }

    status.Value()->SetColor(LabelColor);
    info_ = info.Value();
    pending_ = pending.Value();
    details_ = details.Value();
    manual_ = manual.Value();
    status_ = status.Value();
    grid.AddRow("Notifications",
                "NotificationList + NotificationItem (pending, buttons, hyperlink, copy)",
                column.Value());
    return Result<void>::Success();
}

Result<SharedPtr<NotificationItem>> NotificationsSample::Show(const Element& source,
                                                              NotificationInfo&& info) noexcept {
    NotificationList* list = NotificationList::Find(source);
    if (!list) {
        Log::Warning(LogUiDemo, "This window has no notification list");
        return Result<SharedPtr<NotificationItem>>::Failure(ErrorCode::NotFound);
    }

    auto item = list->AddNotification(Move(info));
    if (!item) {
        Log::Warning(LogUiDemo, "The notification could not be shown: {Error}",
                     ErrorCodeName(item.Error()));
    }

    return item;
}

void NotificationsSample::SetStatus(StringView text) noexcept {
    auto shaped = statusText_.TryAssign(text);
    if (shaped) {
        auto line = TryFormat(context_.allocator, "Last event: {}", text);
        shaped = line ? BindPlainLabel(*status_, shaper_, Text::FromValue(line.Value().View()),
                                       SmallFontSize)
                      : Result<void>::Failure(line.Error());
    }

    if (!shaped) {
        Log::Warning(LogUiDemo, "The notification status could not be updated: {Error}",
                     ErrorCodeName(shaped.Error()));
    }
}

void NotificationsSample::ShowInfo() noexcept {
    NotificationInfo info(context_.allocator);
    info.text = Loc("Gallery.Notifications.Info", "Asset saved");
    if (Show(*info_, Move(info))) {
        SetStatus("Info shown");
    }
}

// 단추가 누른 그 알림을 바꾼다(알림마다 대상 홀더 — 여러 번 띄워도 섞이지 않는다).
void NotificationsSample::Act(const WeakPtr<NotificationItem>& target, NotificationAction action,
                              StringView event) noexcept {
    const auto item = target.Lock();
    if (!item) {
        return;
    }

    switch (action) {
    case NotificationAction::Complete:
        item->SetCompletionState(NotificationCompletionState::Success);
        item->ExpireAndFadeout();
        break;
    case NotificationAction::Fail:
        item->SetCompletionState(NotificationCompletionState::Fail);
        break;
    case NotificationAction::Retry:
        item->SetCompletionState(NotificationCompletionState::Pending);
        break;
    case NotificationAction::Dismiss:
        item->Fadeout();
        break;
    }

    SetStatus(event);
}

Delegate<void()> NotificationsSample::MakeAction(const SharedPtr<WeakPtr<NotificationItem>>& target,
                                                 NotificationAction action,
                                                 StringView event) noexcept {
    NotificationsSample* self = this;
    return Delegate<void()>::CreateLambda(
        [self, target, action, event]() noexcept { self->Act(*target, action, event); });
}

void NotificationsSample::ShowPending() noexcept {
    auto target = SharedPtr<WeakPtr<NotificationItem>>::TryMake(context_.allocator);
    if (!target) {
        Log::Warning(LogUiDemo, "The pending notification target could not be made");
        return;
    }

    NotificationInfo info(context_.allocator);
    info.text = Loc("Gallery.Notifications.Pending", "Building lighting...");
    info.fireAndForget = false;
    info.defaultState = NotificationCompletionState::Pending;
    const SharedPtr<WeakPtr<NotificationItem>>& holder = target.Value();
    const bool added =
        info.buttons.TryPushBack(
            {.text = Loc("Gallery.Notifications.Complete", "Complete"),
             .onClicked = MakeAction(holder, NotificationAction::Complete, "Completed")}) &&
        info.buttons.TryPushBack(
            {.text = Loc("Gallery.Notifications.Fail", "Fail"),
             .onClicked = MakeAction(holder, NotificationAction::Fail, "Failed")}) &&
        info.buttons.TryPushBack(
            {.text = Loc("Gallery.Notifications.Retry", "Retry"),
             .onClicked = MakeAction(holder, NotificationAction::Retry, "Retrying"),
             .visibleIn = NotificationCompletionState::Fail}) &&
        info.buttons.TryPushBack(
            {.text = Loc("Gallery.Notifications.Dismiss", "Dismiss"),
             .onClicked = MakeAction(holder, NotificationAction::Dismiss, "Dismissed"),
             .visibleIn = NotificationCompletionState::Fail});
    if (!added) {
        Log::Warning(LogUiDemo, "The pending notification buttons could not be made");
        return;
    }

    if (auto item = Show(*pending_, Move(info))) {
        *holder = WeakPtr<NotificationItem>(item.Value());
        pendingItem_ = WeakPtr<NotificationItem>(item.Value());
        SetStatus("Pending shown");
    }
}

void NotificationsSample::ShowDetails() noexcept {
    NotificationInfo info(context_.allocator);
    NotificationsSample* self = this;
    info.text = Loc("Gallery.Notifications.Imported", "Import finished");
    info.subText = Loc("Gallery.Notifications.ImportedDetail", "12 assets were imported.");
    info.useCopyToClipboard = true;
    info.onHyperlink =
        Delegate<void()>::CreateLambda([self]() noexcept { self->SetStatus("Show Log clicked"); });
    info.checkBoxText = Loc("Gallery.Notifications.DontShow", "Don't show again");
    info.onCheckBoxChanged =
        Delegate<void(CheckState)>::CreateLambda([self](CheckState state) noexcept {
            self->SetStatus(state == CheckState::Checked ? "Don't show again: on"
                                                         : "Don't show again: off");
        });
    if (Show(*details_, Move(info))) {
        SetStatus("Details shown");
    }
}

void NotificationsSample::ShowManual() noexcept {
    auto target = SharedPtr<WeakPtr<NotificationItem>>::TryMake(context_.allocator);
    if (!target) {
        Log::Warning(LogUiDemo, "The manual notification target could not be made");
        return;
    }

    NotificationInfo info(context_.allocator);
    info.text = Loc("Gallery.Notifications.Manual", "Source control is offline");
    info.fireAndForget = false;
    info.useThrobber = false;
    const SharedPtr<WeakPtr<NotificationItem>>& holder = target.Value();
    const bool added = static_cast<bool>(info.buttons.TryPushBack(
        {.text = Loc("Gallery.Notifications.Dismiss", "Dismiss"),
         .onClicked = MakeAction(holder, NotificationAction::Dismiss, "Manual dismissed"),
         .visibleIn = NotificationCompletionState::None}));
    if (!added) {
        Log::Warning(LogUiDemo, "The manual notification button could not be made");
        return;
    }

    if (auto item = Show(*manual_, Move(info))) {
        *holder = WeakPtr<NotificationItem>(item.Value());
        manualItem_ = WeakPtr<NotificationItem>(item.Value());
        SetStatus("Manual shown");
    }
}

void NotificationsSample::ShowSnapshotSet() noexcept {
    ShowDetails();
    ShowPending();
    ShowInfo();
}

Button* NotificationsSample::InfoButton() const noexcept {
    return info_.Get();
}

Button* NotificationsSample::PendingButton() const noexcept {
    return pending_.Get();
}

Button* NotificationsSample::DetailsButton() const noexcept {
    return details_.Get();
}

Button* NotificationsSample::ManualButton() const noexcept {
    return manual_.Get();
}

NotificationItem* NotificationsSample::PendingItem() const noexcept {
    return pendingItem_.Lock().Get();
}

NotificationItem* NotificationsSample::ManualItem() const noexcept {
    return manualItem_.Lock().Get();
}

StringView NotificationsSample::Status() const noexcept {
    return statusText_.View();
}

} // namespace rocks::ui::gallery
