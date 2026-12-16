#include "ShellSparksRetire.h"

#include "ShellSparksSave.h"

#include <EditorFramework/EditorFrameworkLog.h>
#include <EditorFramework/Notifications/EditorNotifications.h>

#include <Core/Diagnostics/Log.h>
#include <EditorBackend/ProjectBuild/ProjectRebuildRequest.h>
#include <EditorBackend/ProjectBuild/SparksDiagnosticList.h>
#include <Localization/Loc.h>
#include <ToolElements/Dialogs/CustomDialog.h>
#include <UiFramework/Menus/MenuBuilder.h>
#include <UiFramework/Notifications/NotificationInfo.h>
#include <UiFramework/Text/CommonText.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiFramework/Text/TextLabel.h>

namespace rocks::editor {

namespace {

// 확인 대화상자 단추 번호다(CustomDialog 결과).
constexpr int32 RetirePromptRetireButton = 0;
// 항목의 kind와 manifest 키를 나누는 글자다(`<kind>:<키>`).
constexpr char RetireEntryKindSeparator = ':';
// 여럿일 때 키 줄 사이 글이다.
constexpr StringView RetirePromptKeySeparator = "\n";

// 행 메뉴 항목과 툴팁이다(Docs/Design/ScriptRuntime/37-EI6f4d.ko.md 32.127절 d4-D1).
constexpr TextLiteral RetireMenuText = Loc("Shell.Sparks.RetireId", "Retire ID");
constexpr TextLiteral RetireMenuToolTipText =
    Loc("Shell.Sparks.RetireIdToolTip",
        "Retire the stable IDs of the selected diagnostics; saved data that uses them no longer "
        "loads");
constexpr TextLiteral RetireTooManyText =
    Loc("Shell.Sparks.RetireTooMany", "Select at most {Count} IDs to retire at once");
constexpr TextLiteral RetireOffText = Loc("Shell.Sparks.RetireOff", "Sparks compiles are off");
constexpr TextLiteral RetireBusyText =
    Loc("Shell.Sparks.RetireBusy", "Stable IDs are being retired");
// 확인 대화상자다(d4-D2).
constexpr TextLiteral RetirePromptTitleText =
    Loc("Shell.Sparks.RetirePromptTitle", "Retire Stable IDs");
constexpr TextLiteral RetirePromptOneText =
    Loc("Shell.Sparks.RetirePromptOne", "Retire the stable ID ''{Key}''? Saved data that uses it "
                                        "will no longer load into this field.");
constexpr TextLiteral RetirePromptManyText =
    Loc("Shell.Sparks.RetirePromptMany", "Retire {Count} stable IDs? Saved data that uses them "
                                         "will no longer load into those fields.\n{Keys}");
constexpr TextLiteral RetirePromptRetireText = Loc("Shell.Sparks.RetirePromptRetire", "Retire");
constexpr TextLiteral RetirePromptCancelText = ui::CommonText::Cancel;
// 은퇴를 걸지 못했을 때의 알림이다(d4-D2).
constexpr TextLiteral RetireRefusedText =
    Loc("Shell.Sparks.RetireRefused", "The stable IDs could not be retired ({Reason})");

// 항목의 manifest 키다(`<kind>:` 뒤 — 없으면 항목 그대로).
StringView RetireEntryKey(StringView entry) noexcept {
    for (usize index = 0; index < entry.ByteCount(); ++index) {
        if (entry.Data()[index] == RetireEntryKindSeparator) {
            return StringView(entry.Data() + index + 1, entry.ByteCount() - index - 1);
        }
    }

    return entry;
}

} // namespace

ShellSparksRetire::ShellSparksRetire(Allocator& allocator, SharedPtr<ui::TextShaper> shaper,
                                     ShellSparksSave& save,
                                     EditorNotifications& notifications) noexcept
    : allocator_(allocator), shaper_(Move(shaper)), save_(save), notifications_(notifications),
      entries_(allocator), menuEntries_(allocator) {
}

ShellSparksRetire::~ShellSparksRetire() noexcept {
    DetachWindow();
}

void ShellSparksRetire::AttachWindow(const SharedPtr<ui::Element>& anchor) noexcept {
    anchor_ = anchor;
}

void ShellSparksRetire::DetachWindow() noexcept {
    if (IsPrompting()) {
        (void)prompt_->Close();
    }

    prompt_.Reset();
    entries_.Clear();
    anchor_.Reset();
}

Text ShellSparksRetire::BlockedReason(usize count) const noexcept {
    if (count > MaxRetireIdsPerCompile) {
        return Text::Format(RetireTooManyText,
                            {{"Count", static_cast<uint32>(MaxRetireIdsPerCompile)}});
    }

    if (!save_.IsEnabled()) {
        return Text(RetireOffText);
    }

    if (save_.IsRetiring()) {
        return Text(RetireBusyText);
    }

    return Text();
}

void ShellSparksRetire::AddMenuEntry(ui::MenuBuilder& menu, Span<const usize> selected) noexcept {
    menuEntries_.Clear();
    const SparksDiagnosticList& list = save_.Diagnostics();
    menuVersion_ = list.Version();
    const Span<const SparksDiagnostic> diagnostics = list.Diagnostics();
    for (const usize index : selected) {
        if (index >= diagnostics.Size() || diagnostics[index].retireEntry.IsEmpty()) {
            continue;
        }

        const StringView entry = diagnostics[index].retireEntry.View();
        bool seen = false;
        for (const String& kept : menuEntries_) {
            seen = seen || kept.View() == entry;
        }

        if (seen) {
            continue;
        }

        String copy(allocator_);
        auto kept = copy.TryAssign(entry);
        if (kept) {
            kept = menuEntries_.TryPushBack(Move(copy));
        }

        if (!kept) {
            // 일부만 은퇴하지 않는다 — 항목을 달지 않는다.
            Log::Warning(LogEditorFramework, "The Retire ID menu entry could not be made ({Error})",
                         ErrorCodeName(kept.Error()));
            menuEntries_.Clear();
            return;
        }
    }

    if (menuEntries_.IsEmpty()) {
        return;
    }

    Text blocked = BlockedReason(menuEntries_.Size());
    const bool allowed = blocked.IsEmpty();
    ShellSparksRetire* self = this;
    menu.AddEntry(Text(RetireMenuText),
                  {.execute = Delegate<void()>::CreateLambda(
                       [self]() noexcept { self->ConfirmMenuEntries(); }),
                   .canExecute = Delegate<bool()>::CreateLambda([self]() noexcept {
                       return self->BlockedReason(self->menuEntries_.Size()).IsEmpty();
                   }),
                   .toolTip = allowed ? Text(RetireMenuToolTipText) : Move(blocked)});
}

void ShellSparksRetire::ConfirmMenuEntries() noexcept {
    // 메뉴를 연 뒤 compile이 목록을 바꿨으면 고른 항목이 지금 목록과 다를 수 있다(d3 재리뷰 N1).
    if (save_.Diagnostics().Version() != menuVersion_) {
        Log::Info(LogEditorFramework,
                  "The Sparks diagnostics changed; select the IDs to retire again");
        return;
    }

    StringView views[MaxRetireIdsPerCompile];
    if (menuEntries_.Size() > MaxRetireIdsPerCompile) {
        return;
    }

    for (usize index = 0; index < menuEntries_.Size(); ++index) {
        views[index] = menuEntries_[index].View();
    }

    Confirm(Span<const StringView>(views, menuEntries_.Size()));
}

bool ShellSparksRetire::IsPrompting() const noexcept {
    return prompt_ && prompt_->IsOpen();
}

Result<void> ShellSparksRetire::CopyEntries(Span<const StringView> entries,
                                            Array<String>& out) noexcept {
    out.Clear();
    for (const StringView entry : entries) {
        String copy(allocator_);
        auto kept = copy.TryAssign(entry);
        if (kept) {
            kept = out.TryPushBack(Move(copy));
        }

        if (!kept) {
            out.Clear();
            return kept;
        }
    }

    return Result<void>::Success();
}

Result<void> ShellSparksRetire::MakeMessage(Text& out) const noexcept {
    if (entries_.Size() == 1) {
        out = Text::Format(RetirePromptOneText,
                           {{"Key", Text::FromValue(RetireEntryKey(entries_[0].View()))}});
        return Result<void>::Success();
    }

    String keys(allocator_);
    for (usize index = 0; index < entries_.Size(); ++index) {
        auto added =
            index == 0 ? Result<void>::Success() : keys.TryAppend(RetirePromptKeySeparator);
        if (added) {
            added = keys.TryAppend(RetireEntryKey(entries_[index].View()));
        }

        if (!added) {
            return added;
        }
    }

    out = Text::Format(RetirePromptManyText, {{"Count", static_cast<uint32>(entries_.Size())},
                                              {"Keys", Text::FromValue(keys.View())}});
    return Result<void>::Success();
}

void ShellSparksRetire::Confirm(Span<const StringView> entries) noexcept {
    if (entries.IsEmpty()) {
        return;
    }

    if (IsPrompting()) {
        Log::Info(LogEditorFramework,
                  "A Retire Stable IDs prompt is already open; the request is ignored");
        return;
    }

    if (!anchor_) {
        // 묻지 않고 쓰지 않는다(창 밖 경로 — 계약 위반).
        Log::Error(LogEditorFramework,
                   "The Retire Stable IDs prompt has no window; the IDs are not retired");
        return;
    }

    Result<void> shown = CopyEntries(entries, entries_);
    if (shown) {
        shown = MakeMessage(message_);
    }

    auto dialog = SharedPtr<ui::CustomDialog>::TryMake(allocator_, allocator_, shaper_);
    if (shown && !dialog) {
        shown = Result<void>::Failure(dialog.Error());
    }

    SharedPtr<ui::TextLabel> body;
    if (shown) {
        auto label = ui::MakePlainLabel(allocator_, shaper_, message_.Clone(), ui::NormalFontSize);
        if (label) {
            body = label.Value();
        } else {
            shown = Result<void>::Failure(label.Error());
        }
    }

    if (shown) {
        ui::CustomDialogButton buttons[] = {
            {.text = RetirePromptRetireText,
             .role = ui::CustomDialogButtonRole::Confirm,
             .primary = true},
            {.text = RetirePromptCancelText, .role = ui::CustomDialogButtonRole::Cancel}};
        shown = dialog.Value()->Initialize(
            {.title = RetirePromptTitleText, .content = body, .buttons = buttons});
    }

    if (shown) {
        prompt_ = dialog.Value();
        ShellSparksRetire* self = this;
        shown = prompt_->Show(*anchor_,
                              ui::CustomDialog::ClosedCallback::CreateLambda(
                                  [self](int32 result) noexcept { self->HandleClosed(result); }));
        if (!shown) {
            prompt_.Reset();
        }
    }

    if (!shown) {
        entries_.Clear();
        Log::Warning(LogEditorFramework,
                     "The Retire Stable IDs prompt could not be shown ({Error}); the IDs are not "
                     "retired",
                     ErrorCodeName(shown.Error()));
        // 누름에 화면 반응이 없지 않게 거절 알림을 낸다(d4 리뷰 N2).
        NotifyRefused(Text::FromValue(StringView(ErrorCodeName(shown.Error()))));
    }
}

void ShellSparksRetire::HandleClosed(int32 result) noexcept {
    if (result != RetirePromptRetireButton) {
        Log::Info(LogEditorFramework, "Retiring the stable IDs was canceled");
        entries_.Clear();
        return;
    }

    // 상한을 넘는 항목은 Confirm이 묻지 않으므로 오지 않는다. 오면 RequestRetire처럼 거절한다.
    const usize count = entries_.Size();
    Result<void> requested = Result<void>::Failure(ErrorCode::CapacityExceeded);
    if (count <= MaxRetireIdsPerCompile) {
        StringView views[MaxRetireIdsPerCompile];
        for (usize index = 0; index < count; ++index) {
            views[index] = entries_[index].View();
        }

        requested = save_.RequestRetire(Span<const StringView>(views, count));
    }

    entries_.Clear();
    if (requested) {
        return;
    }

    Log::Warning(LogEditorFramework, "The stable IDs could not be retired ({Error})",
                 ErrorCodeName(requested.Error()));
    const Text blocked = BlockedReason(count);
    NotifyRefused(blocked.IsEmpty() ? Text::FromValue(StringView(ErrorCodeName(requested.Error())))
                                    : blocked.Clone());
}

void ShellSparksRetire::NotifyRefused(Text&& reason) noexcept {
    ui::NotificationInfo info(allocator_);
    info.text = Text::Format(RetireRefusedText, {{"Reason", Move(reason)}});
    info.defaultState = ui::NotificationCompletionState::Fail;
    (void)notifications_.AddShowLogLink(info);
    // 원인은 Add가 Warning으로 남긴다(STD93).
    (void)notifications_.Add(Move(info));
}

} // namespace rocks::editor
