#include <EditorFramework/Shell/StartupProjectCombo.h>

#include <EditorFramework/Notifications/EditorNotifications.h>
#include <EditorFramework/Shell/StartupProject.h>

#include <Localization/Loc.h>
#include <UiFramework/Controls/TextComboBox.h>
#include <UiFramework/Text/TextShaper.h>

namespace rocks::editor {

namespace {

// 콤보 항목이다(번호 = StartupProjectMode 값). 값 글자는 식별용이고 화면은 Loc 문구를 보인다.
constexpr StringView StartupProjectOptions[] = {"HomePanel", "MostRecentProject"};
constexpr TextLiteral StartupProjectOptionTexts[] = {
    Loc("Shell.StartupProject.HomePanel", "Home Panel"),
    Loc("Shell.StartupProject.MostRecentProject", "Most Recent Project"),
};
constexpr TextLiteral StartupProjectOptionToolTips[] = {
    Loc("Shell.StartupProject.HomePanelToolTip", "Start with the home panel"),
    Loc("Shell.StartupProject.MostRecentProjectToolTip", "Start with the project opened last"),
};
constexpr TextLiteral StartupProjectSaveFailedText =
    Loc("Shell.StartupProject.SaveFailed", "The startup setting could not be saved");

int32 OptionIndex(StartupProjectMode mode) noexcept {
    return static_cast<int32>(mode);
}

void NotifySaveFailed(Allocator& allocator, EditorNotifications* notifications) noexcept {
    if (notifications == nullptr) {
        return;
    }

    ui::NotificationInfo info(allocator);
    info.text = Text(StartupProjectSaveFailedText);
    info.defaultState = ui::NotificationCompletionState::Fail;
    if (notifications->HasShowLog()) {
        (void)notifications->AddShowLogLink(info);
    }

    // 띄우지 못하면 Add가 원인 Warning을 남긴다(STD93).
    (void)notifications->Add(Move(info));
}

} // namespace

Result<void> ChangeStartupProject(Allocator& allocator, StartupProject& startup,
                                  StartupProjectMode mode,
                                  EditorNotifications* notifications) noexcept {
    const Result<void> changed = startup.SetMode(mode);
    if (!changed) {
        NotifySaveFailed(allocator, notifications);
    }

    return changed;
}

Result<SharedPtr<ui::TextComboBox>>
MakeStartupProjectCombo(Allocator& allocator, SharedPtr<ui::TextShaper> shaper,
                        StartupProjectComboArgs&& args) noexcept {
    using Out = SharedPtr<ui::TextComboBox>;
    if (args.startup == nullptr || !shaper) {
        return Result<Out>::Failure(ErrorCode::InvalidArgument);
    }

    auto combo = SharedPtr<ui::TextComboBox>::TryMake(allocator, allocator, Move(shaper));
    if (!combo) {
        return Result<Out>::Failure(combo.Error());
    }

    // 콜백은 콤보가 쥐므로 콤보 날 포인터는 콜백보다 오래 산다.
    ui::TextComboBox* self = combo.Value().Get();
    Allocator* memory = &allocator;
    auto changed = [self, memory, startup = args.startup, notifications = args.notifications,
                    onChanged = Move(args.onChanged)](int32 index, StringView,
                                                      ui::SelectionCause cause) mutable noexcept {
        // Direct는 코드가 맞춘 고름이다(아래 되돌리기 포함).
        if (cause == ui::SelectionCause::Direct || index < 0) {
            return;
        }

        if (ChangeStartupProject(*memory, *startup, static_cast<StartupProjectMode>(index),
                                 notifications)) {
            onChanged.ExecuteIfBound();
            return;
        }

        (void)self->Select(OptionIndex(startup->Mode()), ui::SelectionCause::Direct);
    };
    // 콜백 상태가 delegate 안 칸보다 크다(onChanged) — allocator에 담는다.
    auto selected = ui::TextComboBox::SelectionHandler::TryCreateLambda(allocator, Move(changed));
    if (!selected) {
        return Result<Out>::Failure(selected.Error());
    }

    ui::TextComboBox::Args comboArgs{
        .options = StartupProjectOptions,
        .selected = OptionIndex(args.startup->Mode()),
        .fontSize = args.fontSize,
        .onSelectionChanged = Move(selected.Value()),
        .labelFor = ui::TextComboBox::LabelFactory::CreateLambda(
            [](usize index) noexcept { return Text(StartupProjectOptionTexts[index]); }),
        .toolTipFor = ui::TextComboBox::LabelFactory::CreateLambda(
            [](usize index) noexcept { return Text(StartupProjectOptionToolTips[index]); })};
    if (auto ready = combo.Value()->Initialize(Move(comboArgs)); !ready) {
        return Result<Out>::Failure(ready.Error());
    }

    combo.Value()->SetEnabled(args.startup->CanChange());
    return combo;
}

} // namespace rocks::editor
