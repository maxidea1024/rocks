#include "ShellSparksStopNotice.h"

#include <EditorFramework/EditorFrameworkLog.h>
#include <EditorFramework/Notifications/EditorNotifications.h>

#include <Core/Diagnostics/Log.h>
#include <Core/Text/StringBuilder.h>
#include <Localization/Loc.h>
#include <UiFramework/Controls/Button.h>
#include <UiFramework/Notifications/NotificationItem.h>

namespace rocks::editor {

namespace {

constexpr TextLiteral SparksStoppedText = Loc("Shell.SparksDebug.Stopped", "Sparks script stopped");
constexpr TextLiteral SparksFaultText =
    Loc("Shell.SparksDebug.Fault", "Sparks script stopped on a fault");
constexpr TextLiteral SparksWaitingText =
    Loc("Shell.SparksDebug.Waiting", "Waiting for a Sparks debugger to attach");
constexpr TextLiteral SparksResumeText = Loc("Shell.SparksDebug.Resume", "Resume");
constexpr TextLiteral SparksStopText = Loc("Shell.SparksDebug.Stop", "Stop");
// 단추의 순서다.
constexpr StoppedControl NoticeButtons[] = {StoppedControl::Resume, StoppedControl::Stop};

} // namespace

ShellSparksStopNotice::ShellSparksStopNotice(Allocator& allocator,
                                             EditorNotifications& notifications) noexcept
    : allocator_(allocator), notifications_(notifications) {
}

SharedPtr<ui::NotificationItem> ShellSparksStopNotice::Shown() const noexcept {
    SharedPtr<ui::NotificationItem> item = item_.Lock();
    return item && !item->IsFadingOut() ? item : SharedPtr<ui::NotificationItem>();
}

void ShellSparksStopNotice::Show(const ScriptDebugStop& stop) noexcept {
    const Text text(stop.waiting           ? SparksWaitingText
                    : stop.fault.IsEmpty() ? SparksStoppedText
                                           : SparksFaultText);
    // 파일과 줄, fault의 종류는 이름이라 번역하지 않는다.
    StringBuilder<256> place(allocator_);
    if (!stop.waiting) {
        place.AppendFormat("{}:{}", stop.path, stop.line);
        if (!stop.fault.IsEmpty()) {
            place.AppendFormat("\n{}", stop.fault);
        }
    }

    const Text detail = Text::FromValue(place.View());
    if (const SharedPtr<ui::NotificationItem> shown = Shown(); shown) {
        if (!shown->SetText(text) || !shown->SetSubText(detail)) {
            Log::Warning(LogEditorFramework, "The Sparks stop notification could not be updated");
        }

        return;
    }

    ui::NotificationInfo info(allocator_);
    info.text = text.Clone();
    info.subText = detail.Clone();
    // 이어 갈 때까지 남는다.
    info.fireAndForget = false;
    info.useThrobber = false;
    info.useSuccessFailIcons = false;
    for (const StoppedControl control : NoticeButtons) {
        const bool resume = control == StoppedControl::Resume;
        if (auto added = info.buttons.TryPushBack(ui::NotificationButtonInfo{
                .text = Text(resume ? SparksResumeText : SparksStopText)});
            !added) {
            Log::Warning(LogEditorFramework,
                         "The Sparks stop notification could not be built ({Error})",
                         ErrorCodeName(added.Error()));
            return;
        }
    }

    // 띄우지 못하면 Add가 원인 Warning을 남긴다.
    if (auto added = notifications_.Add(Move(info)); added) {
        // 단추는 Pending에서 보인다.
        added.Value()->SetCompletionState(ui::NotificationCompletionState::Pending);
        item_ = added.Value();
    }
}

void ShellSparksStopNotice::Hide() noexcept {
    if (const SharedPtr<ui::NotificationItem> shown = Shown(); shown) {
        shown->Fadeout();
    }

    item_.Reset();
}

StoppedControl ShellSparksStopNotice::ControlAt(const ui::Element& element) const noexcept {
    const SharedPtr<ui::NotificationItem> shown = Shown();
    usize index = 0;
    for (const StoppedControl control : NoticeButtons) {
        if (shown && IsInsideElement(element, shown->ButtonAt(index++))) {
            return control;
        }
    }

    return StoppedControl::None;
}

} // namespace rocks::editor
