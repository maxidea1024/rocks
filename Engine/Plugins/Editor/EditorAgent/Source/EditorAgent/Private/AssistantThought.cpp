#include "AssistantThought.h"

#include "AssistantStyle.h"
#include "AssistantText.h"

#include <Base/InitializerList.h>
#include <Localization/Loc.h>
#include <UiCore/Styles/CoreIcons.h>
#include <UiFramework/Controls/Button.h>
#include <UiFramework/Layout/HorizontalStack.h>
#include <UiFramework/Layout/VerticalStack.h>
#include <UiFramework/Text/RichText/RichText.h>
#include <UiFramework/Text/TextLabel.h>

namespace rocks::editor {

namespace {

constexpr float ThoughtGap = 6.0f;
constexpr Vec4 HeadPadding{4, 3, 4, 3};
// 단추의 끝에서 아이콘의 그림까지다.
constexpr float IconInset = 6.0f;
// 생각의 글은 아이콘 뒤에 맞춘다.
constexpr Vec4 BodyPadding{26, 4, 0, 0};

} // namespace

AssistantThought::AssistantThought(Allocator& allocator, AssistantView& view, uint64 entry) noexcept
    : AssistantBlock(allocator, view), entry_(entry) {
}

AssistantThought::~AssistantThought() noexcept = default;

Result<void> AssistantThought::Build() noexcept {
    AssistantParts& parts = view_.parts;
    auto stack = parts.Column();
    auto row = parts.Row(ThoughtGap);
    icon_ = parts.Icon(assistant_icons::Thought, AssistantStyle::IconSize,
                       ui::ColorRef{ui::ColorSource::Foreground});
    spinner_ = parts.Spinner(AssistantStyle::IconSize);
    title_ = parts.Label(Text(), AssistantStyle::Body(), ui::ColorRef{ui::ColorSource::Foreground});
    chevron_ = parts.Icon(ui::icons::ChevronDown, AssistantStyle::ChevronSize,
                          ui::ColorRef{ui::ColorSource::Foreground});
    const ui::StackSlot middle{.alignment = ui::StackAlignment::Center};
    parts.Add(row, icon_, middle);
    parts.Add(row, spinner_, middle);
    parts.Add(row, title_, middle);
    parts.Add(row, chevron_, middle);
    head_ = parts.ButtonOf(row, AssistantStyle::PlainButton(AssistantStyle::ChatRowRadius),
                           Delegate<void()>::CreateLambda([this]() noexcept {
                               view_.actions.SetFold(entry_, open_ ? AgentChatFold::Closed
                                                                   : AgentChatFold::Open);
                           }));
    text_ = parts.Selectable({}, AssistantStyle::Body(), AssistantStyle::Dim());
    body_ = parts.Pad(BodyPadding, text_);
    ui::StackSlot start;
    start.alignment = ui::StackAlignment::Start;
    parts.Add(stack, head_, start);
    parts.Add(stack, body_);
    if (parts.IsGood()) {
        parts.Check(head_->SetContentPadding(HeadPadding));
        parts.Check(SetStyleBrush(ui::StyleBrush::None()));
        parts.Check(TryAddChild(stack));
    }

    return parts.Take();
}

float AssistantThought::Outdent() const noexcept {
    return IconInset;
}

Result<void> AssistantThought::Refresh(const AgentChat& chat) noexcept {
    const AgentChatEntry* const entry = chat.Entry(entry_);
    if (entry == nullptr || shown_ == entry->revision) {
        return Result<void>::Success();
    }

    shown_ = entry->revision;
    AssistantParts& parts = view_.parts;
    const bool thinking = entry->ended == 0 && chat.IsWorking();
    icon_->SetVisibility(thinking ? ui::Visibility::Collapsed : ui::Visibility::HitTestInvisible);
    spinner_->SetVisibility(thinking ? ui::Visibility::HitTestInvisible
                                     : ui::Visibility::Collapsed);
    const Text duration = AssistantText::Duration(entry->started, entry->ended);
    const Text title =
        thinking ? Text(Loc("EditorAgent.Thought.Now", "Thinking…"))
        : duration.IsEmpty()
            ? Text(Loc("EditorAgent.Thought.Done", "Thought"))
            : Text::Format(Loc("EditorAgent.Thought.DoneIn", "Thought for {Duration}"),
                           {{"Duration", duration}});
    parts.SetText(title_, title, AssistantStyle::Body());
    parts.Name(head_, title);

    // 생각의 글을 알려 주지 않는 에이전트가 있다. 그러면 펼칠 것이 없다.
    const bool hasText = !entry->text.View().TrimAscii().IsEmpty();
    open_ = hasText && entry->fold == AgentChatFold::Open;
    head_->SetEnabled(hasText);
    chevron_->SetVisibility(hasText ? ui::Visibility::HitTestInvisible : ui::Visibility::Collapsed);
    parts.SetIcon(chevron_, open_ ? ui::icons::ChevronUp : ui::icons::ChevronDown,
                  AssistantStyle::ChevronSize, ui::ColorRef{ui::ColorSource::Foreground});
    body_->SetVisibility(open_ ? ui::Visibility::Visible : ui::Visibility::Collapsed);
    if (open_) {
        parts.SetSelectable(text_, entry->text.View().TrimAscii());
    }

    return parts.Take();
}

} // namespace rocks::editor
