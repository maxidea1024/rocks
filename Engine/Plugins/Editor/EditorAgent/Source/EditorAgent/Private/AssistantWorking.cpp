#include "AssistantWorking.h"

#include "AssistantStyle.h"

#include <Localization/Loc.h>
#include <UiFramework/Layout/HorizontalStack.h>
#include <UiFramework/Text/TextLabel.h>

namespace rocks::editor {

namespace {

constexpr float WorkingGap = 9.0f;

} // namespace

Result<void> AssistantWorking::Build() noexcept {
    AssistantParts& parts = view_.parts;
    auto row = parts.Row(WorkingGap);
    label_ = parts.Paragraph(Text(), AssistantStyle::Body(), AssistantStyle::Dim());
    parts.Add(row, parts.Spinner(AssistantStyle::IconSize),
              {.alignment = ui::StackAlignment::Start});
    parts.Add(row, label_, ui::Fill(1));
    if (parts.IsGood()) {
        parts.Check(SetStyleBrush(ui::StyleBrush::None()));
        parts.Check(TryAddChild(row));
    }

    return parts.Take();
}

Result<void> AssistantWorking::Refresh(const AgentChat& chat) noexcept {
    const Says says = chat.IsStopping()                         ? Says::Stopping
                      : !chat.Requests().IsEmpty()              ? Says::Asking
                      : chat.IsRetrying()                       ? Says::Retrying
                      : chat.IsStarting()                       ? Says::Starting
                      : chat.SilentFor() >= QuietMilliseconds   ? Says::Quiet
                                                                : Says::Working;
    if (says == shown_) {
        return Result<void>::Success();
    }

    shown_ = says;
    Text text;
    switch (says) {
    case Says::Nothing:
        break;
    case Says::Starting:
        text = Loc("EditorAgent.Working.Starting", "Starting the agent…");
        break;
    case Says::Working:
        text = Loc("EditorAgent.Working.Working", "Working…");
        break;
    case Says::Retrying:
        text = Loc("EditorAgent.Working.Retrying", "No answer from the model. Trying again…");
        break;
    case Says::Stopping:
        text = Loc("EditorAgent.Working.Stopping",
                   "Stopping… Press Stop again to end the agent program.");
        break;
    case Says::Asking:
        text = Loc("EditorAgent.Working.Asking", "Waits for your answer below.");
        break;
    case Says::Quiet:
        text = Loc("EditorAgent.Working.Quiet",
                   "No news from the agent for two minutes. You can keep waiting or stop it.");
        break;
    }

    view_.parts.SetText(label_, text, AssistantStyle::Body());
    return view_.parts.Take();
}

} // namespace rocks::editor
