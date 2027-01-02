#include "ShellOutputLogPreferences.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Text/StringBuilder.h>
#include <EditorBackend/Diagnostics/OutputLogSettings.generated.h>
#include <EditorFramework/EditorFrameworkLog.h>
#include <EditorFramework/Settings/UserNameList.h>
#include <Localization/Loc.h>
#include <UiFramework/Menus/MenuBuilder.h>

namespace rocks::editor {

namespace ShellOutputLogPreferences_cpp {

namespace {

constexpr StringView TimestampsTarget = "Editor.OutputLog.timestamps";
constexpr StringView ClearOnTryoutTarget = "Editor.OutputLog.clearOnTryout";
constexpr StringView HiddenCategoriesTarget = "Editor.OutputLog.hiddenCategories";

struct TimestampChoice {
    OutputLogTimestampMode mode;
    ui::OutputLogTimestamps shown;
    // 설정 파일에 쓰는 이름이다(열거자 이름).
    StringView token;
    TextLiteral label;
    TextLiteral toolTip;
};

// UE ELogTimes의 이름과 설명이다(NoExportTypes.h 105–125행).
constexpr TimestampChoice TimestampChoices[] = {
    {OutputLogTimestampMode::None, ui::OutputLogTimestamps::None, "None",
     Loc("Shell.OutputLog.Timestamps.None", "None"),
     Loc("Shell.OutputLog.Timestamps.None.ToolTip", "Do not display log timestamps.")},
    {OutputLogTimestampMode::Utc, ui::OutputLogTimestamps::Utc, "Utc",
     Loc("Shell.OutputLog.Timestamps.Utc", "UTC"),
     Loc("Shell.OutputLog.Timestamps.Utc.ToolTip", "Display log timestamps in UTC.")},
    {OutputLogTimestampMode::SinceStart, ui::OutputLogTimestamps::SinceStart, "SinceStart",
     Loc("Shell.OutputLog.Timestamps.SinceStart", "Time since application start"),
     Loc("Shell.OutputLog.Timestamps.SinceStart.ToolTip",
         "Display log timestamps in seconds elapsed since the editor started.")},
    {OutputLogTimestampMode::Local, ui::OutputLogTimestamps::Local, "Local",
     Loc("Shell.OutputLog.Timestamps.Local", "Local time"),
     Loc("Shell.OutputLog.Timestamps.Local.ToolTip", "Display log timestamps in local time.")}};

struct FilterField {
    ui::OutputLogVerbosity verbosity;
    OutputLogFilterMode OutputLogSettings::* value;
    StringView target;
};

constexpr FilterField FilterFields[ui::OutputLogVerbosityCount] = {
    {ui::OutputLogVerbosity::Messages, &OutputLogSettings::messages, "Editor.OutputLog.messages"},
    {ui::OutputLogVerbosity::Warnings, &OutputLogSettings::warnings, "Editor.OutputLog.warnings"},
    {ui::OutputLogVerbosity::Errors, &OutputLogSettings::errors, "Editor.OutputLog.errors"}};

struct FilterChoice {
    OutputLogFilterMode mode;
    ui::OutputLogLevelFilter shown;
    StringView token;
};

constexpr FilterChoice FilterChoices[] = {
    {OutputLogFilterMode::Filtered, ui::OutputLogLevelFilter::Filtered, "Filtered"},
    {OutputLogFilterMode::All, ui::OutputLogLevelFilter::All, "All"},
    {OutputLogFilterMode::None, ui::OutputLogLevelFilter::None, "None"}};

constexpr TextLiteral TimestampsMenuLabel =
    Loc("Shell.OutputLog.TimestampMode", "Timestamp Mode: {Mode}");
constexpr TextLiteral TimestampsMenuToolTip =
    Loc("Shell.OutputLog.TimestampMode.ToolTip",
        "The display mode for timestamps in the output log window");
constexpr TextLiteral ClearOnTryoutLabel = Loc("Shell.OutputLog.ClearOnTryout", "Clear on Tryout");
constexpr TextLiteral ClearOnTryoutToolTip =
    Loc("Shell.OutputLog.ClearOnTryout.ToolTip",
        "Enable clearing of the Output Log on Tryout startup.");

// 표에 없는 값은 첫 항목(기본값)이다.
const TimestampChoice& ChoiceOf(OutputLogTimestampMode mode) noexcept {
    for (const TimestampChoice& choice : TimestampChoices) {
        if (choice.mode == mode) {
            return choice;
        }
    }

    return TimestampChoices[0];
}

const FilterChoice& ChoiceOf(ui::OutputLogLevelFilter shown) noexcept {
    for (const FilterChoice& choice : FilterChoices) {
        if (choice.shown == shown) {
            return choice;
        }
    }

    return FilterChoices[0];
}

ui::OutputLogLevelFilter ShownFilter(OutputLogFilterMode mode) noexcept {
    for (const FilterChoice& choice : FilterChoices) {
        if (choice.mode == mode) {
            return choice.shown;
        }
    }

    return ui::OutputLogLevelFilter::Filtered;
}

} // namespace

} // namespace ShellOutputLogPreferences_cpp

ShellOutputLogPreferences::ShellOutputLogPreferences(Allocator& allocator) noexcept
    : allocator_(allocator), writer_(LogEditorFramework, "Output Log"), own_(allocator),
      views_(allocator) {
}

void ShellOutputLogPreferences::Attach(config::ConfigContext& settings,
                                       platform::FileSystem& files) noexcept {
    // 실패는 writer가 Warning이나 Error로 남긴다.
    if (auto value = writer_.Attach(settings, files, GeneratedType<OutputLogSettings>::Id());
        value) {
        attached_ = static_cast<const OutputLogSettings*>(value.Value());
    }
}

Result<void> ShellOutputLogPreferences::Show(const SharedPtr<ui::OutputLog>& log) noexcept {
    using namespace ShellOutputLogPreferences_cpp;
    usize index = 0;
    while (index < views_.Size()) {
        if (views_[index].Lock()) {
            ++index;
            continue;
        }

        // 닫힌 창을 잊는다.
        (void)views_.TryRemoveAt(index, 1);
    }

    if (auto added = views_.TryPushBack(WeakPtr<ui::OutputLog>(log)); !added) {
        return added;
    }

    const OutputLogSettings& values = Values();
    log->SetTimestamps(ChoiceOf(values.timestamps).shown);
    for (const FilterField& field : FilterFields) {
        log->SetLevelFilter(field.verbosity, ShownFilter(values.*field.value));
    }

    return log->HideCategories(values.hiddenCategories.View());
}

Result<void> ShellOutputLogPreferences::FillMenu(ui::MenuBuilder& menu, ui::OutputLog&) noexcept {
    using namespace ShellOutputLogPreferences_cpp;
    ShellOutputLogPreferences* self = this;
    const Text mode = ChoiceOf(Values().timestamps).label;
    menu.BeginSection();
    menu.AddSubMenu(
        TimestampsMenuLabel.Format({{"Mode", mode}}),
        ui::MenuFill::CreateLambda([self](ui::MenuBuilder& sub) noexcept {
            sub.BeginSection();
            for (const TimestampChoice& choice : TimestampChoices) {
                const OutputLogTimestampMode picked = choice.mode;
                sub.AddEntry(
                    choice.label,
                    {.execute = Delegate<void()>::CreateLambda(
                         [self, picked]() noexcept { self->SetTimestamps(picked); }),
                     .isChecked = Delegate<bool()>::CreateLambda(
                         [self, picked]() noexcept { return self->Values().timestamps == picked; }),
                     .check = ui::MenuCheckKind::Radio,
                     .toolTip = choice.toolTip});
            }

            return Result<void>::Success();
        }),
        {.toolTip = TimestampsMenuToolTip});
    menu.AddEntry(ClearOnTryoutLabel,
                  {.execute = Delegate<void()>::CreateLambda([self]() noexcept {
                       self->SetClearOnTryout(!self->Values().clearOnTryout);
                   }),
                   .isChecked = Delegate<bool()>::CreateLambda(
                       [self]() noexcept { return self->Values().clearOnTryout; }),
                   .check = ui::MenuCheckKind::Check,
                   .toolTip = ClearOnTryoutToolTip});
    return Result<void>::Success();
}

void ShellOutputLogPreferences::SaveFilters(ui::OutputLog& log) noexcept {
    using namespace ShellOutputLogPreferences_cpp;
    Array<String> hidden(allocator_);
    StringBuilder<> text(allocator_);
    Result<void> made = log.HiddenCategories(hidden);
    if (made) {
        made = JoinUserNames(hidden.View(), text);
    }

    if (!made) {
        Log::Warning(LogEditorFramework, "The Output Log filters could not be saved ({Error})",
                     ErrorCodeName(made.Error()));
        return;
    }

    if (!writer_.IsAttached()) {
        for (const FilterField& field : FilterFields) {
            own_.*field.value = ChoiceOf(log.LevelFilter(field.verbosity)).mode;
        }

        own_.hiddenCategories = Move(hidden);
        return;
    }

    UserSettingValue values[] = {{FilterFields[0].target, {}},
                                 {FilterFields[1].target, {}},
                                 {FilterFields[2].target, {}},
                                 {HiddenCategoriesTarget, text.View()}};
    for (usize index = 0; index < ui::OutputLogVerbosityCount; ++index) {
        values[index].value = ChoiceOf(log.LevelFilter(FilterFields[index].verbosity)).token;
    }

    // 실패는 writer가 남긴다.
    (void)writer_.Write(values);
}

void ShellOutputLogPreferences::OnTryoutStarting() noexcept {
    if (!Values().clearOnTryout) {
        return;
    }

    for (const WeakPtr<ui::OutputLog>& view : views_) {
        if (const SharedPtr<ui::OutputLog> log = view.Lock()) {
            // 아직 읽지 않은 줄까지 비운다.
            log->Refresh();
            log->ClearLog();
        }
    }
}

void ShellOutputLogPreferences::SetTimestamps(OutputLogTimestampMode mode) noexcept {
    using namespace ShellOutputLogPreferences_cpp;
    const TimestampChoice& choice = ChoiceOf(mode);
    if (!writer_.IsAttached()) {
        own_.timestamps = mode;
    } else if (!writer_.Write(TimestampsTarget, choice.token)) {
        // 실패는 writer가 남긴다.
        return;
    }

    for (const WeakPtr<ui::OutputLog>& view : views_) {
        if (const SharedPtr<ui::OutputLog> log = view.Lock()) {
            log->SetTimestamps(choice.shown);
        }
    }
}

void ShellOutputLogPreferences::SetClearOnTryout(bool clears) noexcept {
    using namespace ShellOutputLogPreferences_cpp;
    if (writer_.IsAttached()) {
        (void)writer_.Write(ClearOnTryoutTarget, clears ? StringView("true") : StringView("false"));
    } else {
        own_.clearOnTryout = clears;
    }
}

} // namespace rocks::editor
