#include "AssistantPlanCard.h"

#include "AssistantCard.h"
#include "AssistantStyle.h"

#include <Base/InitializerList.h>
#include <Localization/Loc.h>
#include <UiFramework/Layout/HorizontalStack.h>
#include <UiFramework/Layout/VerticalStack.h>
#include <UiFramework/Text/TextLabel.h>

namespace rocks::editor {

namespace {

constexpr Vec4 StepsPadding{14, 10, 14, 12};
constexpr float StepGap = 8.0f;

} // namespace

AssistantPlanCard::AssistantPlanCard(Allocator& allocator, AssistantView& view,
                                     uint64 entry) noexcept
    : AssistantBlock(allocator, view), entry_(entry) {
}

AssistantPlanCard::~AssistantPlanCard() noexcept = default;

Result<void> AssistantPlanCard::Build() noexcept {
    AssistantParts& parts = view_.parts;
    card_ = parts.Make<AssistantCard>(parts);
    if (card_) {
        parts.Check(card_->Build(Delegate<void()>::CreateLambda([this]() noexcept {
            view_.actions.SetFold(entry_, card_->IsOpen() ? AgentChatFold::Closed
                                                          : AgentChatFold::Open);
        })));
        parts.Check(SetStyleBrush(ui::StyleBrush::None()));
        parts.Check(TryAddChild(card_));
    }

    return parts.Take();
}

Result<void> AssistantPlanCard::Refresh(const AgentChat& chat) noexcept {
    const AgentChatEntry* const entry = chat.Entry(entry_);
    if (entry == nullptr) {
        return Result<void>::Success();
    }

    AssistantParts& parts = view_.parts;
    if (steps_) {
        card_->Body()->RemoveSlot(*steps_);
    }

    auto list = parts.Column(StepGap);
    usize done = 0;
    for (const AgentChatPlanStep& step : entry->steps) {
        const bool isDone = step.state == AgentChatPlanStepState::Done;
        const bool isActive = step.state == AgentChatPlanStepState::Active;
        done += isDone ? 1 : 0;
        auto row = parts.Row(StepGap);
        SharedPtr<ui::Element> mark;
        if (isActive && chat.IsWorking()) {
            mark = parts.Spinner(AssistantStyle::IconSize);
        } else if (isDone) {
            mark = parts.Icon(assistant_icons::Done, AssistantStyle::IconSize,
                              AssistantStyle::Slot(ui::ThemeSlot::Success));
        } else {
            // 빈 동그라미다. 아직 하지 않은 일을 색이 아니라 모양으로 보인다.
            auto ring = parts.Box(ui::StyleBrush::RoundedBox(ui::ThemeSlot::Recessed,
                                                             AssistantStyle::IconSize * 0.5f,
                                                             ui::ThemeSlot::Hover2,
                                                             AssistantStyle::Outline),
                                  {}, {});
            if (ring) {
                ring->SetDesiredSize({AssistantStyle::IconSize, AssistantStyle::IconSize});
            }

            mark = ring;
        }

        parts.Add(row, mark, {.alignment = ui::StackAlignment::Start});
        auto text = parts.Paragraph(Text::FromValue(step.text.View()),
                                    isActive ? AssistantStyle::Strong() : AssistantStyle::Body(),
                                    isDone ? AssistantStyle::Dim()
                                           : ui::ColorRef{ui::ColorSource::Foreground});
        parts.Add(row, text, ui::Fill(1));
        parts.Add(list, row);
    }

    steps_ = parts.Pad(StepsPadding, list);
    parts.Add(card_->Body(), steps_);
    card_->SetHead(assistant_icons::Tasks, AssistantStyle::Dim(),
                   Loc("EditorAgent.Plan.Title", "Tasks"),
                   Text::Format(Loc("EditorAgent.Plan.Progress", "{Done} of {Count}"),
                                {{"Done", done}, {"Count", entry->steps.Size()}}));
    card_->SetOpen(entry->fold != AgentChatFold::Closed);
    return parts.Take();
}

} // namespace rocks::editor
