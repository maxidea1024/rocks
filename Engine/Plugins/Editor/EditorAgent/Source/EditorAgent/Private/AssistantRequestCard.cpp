#include "AssistantRequestCard.h"

#include "AssistantAnswer.h"
#include "AssistantLinkDecorator.h"
#include "AssistantDiffView.h"
#include "AssistantStyle.h"
#include "AssistantText.h"

#include <Base/InitializerList.h>
#include <Core/Move.h>
#include <Core/Text/StringBuilder.h>
#include <Localization/Loc.h>
#include <UiCore/KeyEvent.h>
#include <UiCore/Styles/CoreIcons.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Controls/Button.h>
#include <UiFramework/Controls/EditableText.h>
#include <UiFramework/Controls/EditableTextBox.h>
#include <UiFramework/Layout/HorizontalStack.h>
#include <UiFramework/Layout/VerticalStack.h>
#include <UiFramework/Layout/WrapStack.h>
#include <UiFramework/Scrolling/ScrollView.h>
#include <UiFramework/Text/Markdown/MarkdownView.h>
#include <UiFramework/Text/RichText/RichText.h>
#include <UiFramework/Text/TextLabel.h>

namespace rocks::editor {

namespace {

constexpr Vec4 CardPadding{14, 12, 14, 12};
constexpr float CardGap = 9.0f;
constexpr float HeadGap = 9.0f;
constexpr Vec2 ButtonGap{6, 6};
constexpr float DetailRadius = 6.0f;
constexpr float DetailGap = 8.0f;
constexpr float MaxDetailHeight = 260.0f;
constexpr Vec4 DetailPadding{8, 6, 8, 6};
constexpr usize MaxShownBytes = usize{8} << 10;
constexpr float ChoiceRadius = 6.0f;
constexpr Vec4 ChoicePadding{10, 6, 10, 6};
constexpr float ChoiceGap = 2.0f;
constexpr StringView AnswerSeparator = ", ";
// 까닭을 여는 단추의 크기다. 옆의 글 단추와 높이가 같다.
constexpr float WhySize = 24.0f;

ui::ButtonStyle ChoiceStyle(bool picked) noexcept {
    ui::ButtonStyle style =
        picked ? AssistantStyle::FilledButton(ui::ThemeSlot::Primary, ui::ThemeSlot::PrimaryHover,
                                              ChoiceRadius)
               : AssistantStyle::FilledButton(ui::ThemeSlot::Dropdown, ui::ThemeSlot::Hover,
                                              ChoiceRadius);
    style.normalPadding = ChoicePadding;
    style.pressedPadding = ChoicePadding;
    if (picked) {
        style.normalForeground = AssistantStyle::Slot(ui::ThemeSlot::White);
    }

    return style;
}

} // namespace

AssistantRequestCard::AssistantRequestCard(Allocator& allocator, AssistantView& view,
                                           uint64 request) noexcept
    : AssistantBlock(allocator, view), request_(request), detail_(allocator),
      questions_(allocator) {
}

AssistantRequestCard::~AssistantRequestCard() noexcept = default;

Result<void> AssistantRequestCard::Build() noexcept {
    AssistantParts& parts = view_.parts;
    // 답을 기다리는 것은 대화의 다른 카드와 달라 보여야 한다.
    parts.Check(
        SetStyleBrush(ui::StyleBrush::RoundedBox(ui::ThemeSlot::Panel, AssistantStyle::CardRadius,
                                                 ui::ThemeSlot::Warning, AssistantStyle::Outline)));
    parts.Check(SetPadding(CardPadding));
    return parts.Take();
}

Result<void> AssistantRequestCard::Refresh(const AgentChat& chat) noexcept {
    if (filled_) {
        return Result<void>::Success();
    }

    const AgentChatRequest* request = nullptr;
    for (const AgentChatRequest& asked : chat.Requests()) {
        if (asked.number == request_) {
            request = &asked;
        }
    }

    if (request == nullptr) {
        return Result<void>::Success();
    }

    filled_ = true;
    AssistantParts& parts = view_.parts;
    auto column = parts.Column(CardGap);
    auto head = parts.Row(HeadGap);
    const bool asks = request->kind == AgentChatRequestKind::Question;
    const bool plans = request->kind == AgentChatRequestKind::Plan;
    parts.Add(head,
              parts.Icon(asks    ? assistant_icons::Question
                         : plans ? assistant_icons::Tasks
                                 : assistant_icons::Mode,
                         AssistantStyle::IconSize, AssistantStyle::Slot(ui::ThemeSlot::Warning)),
              {.alignment = ui::StackAlignment::Start});
    const Text title = AssistantText::RequestTitle(*request, view_.agent);
    parts.Add(
        head,
        parts.Paragraph(title, AssistantStyle::Strong(), ui::ColorRef{ui::ColorSource::Foreground}),
        ui::Fill(1));
    parts.Add(column, head);
    AddDetail(*request, column);
    if (request->kind == AgentChatRequestKind::Command) {
        // 상대 경로가 무엇을 가리키는지는 폴더를 알아야 안다.
        const bool told = !request->folder.IsEmpty();
        const Text folder = Text::FromValue(told ? request->folder.View() : chat.ProgramFolder());
        parts.Add(
            column,
            parts.Paragraph(
                told ? Text::Format(Loc("EditorAgent.Request.Folder", "Runs in {Folder}"),
                                    {{"Folder", folder}})
                     : Text::Format(Loc("EditorAgent.Setup.Folder", "Project folder: {Folder}"),
                                    {{"Folder", folder}}),
                AssistantStyle::Small(), AssistantStyle::Dim()));
    }

    AddQuestions(*request, column);
    AddAnswers(*request, column);
    if (parts.IsGood()) {
        parts.Check(SetAccessibility(title, {}, ui::AccessibleBehavior::Custom,
                                     ui::AccessibleBehavior::Auto, true));
        parts.Check(TryAddChild(column));
    }

    return parts.Take();
}

void AssistantRequestCard::AddDetail(const AgentChatRequest& request,
                                     const SharedPtr<ui::VerticalStack>& card) noexcept {
    AssistantParts& parts = view_.parts;
    // 긴 내용은 안에서 스크롤한다. 답하는 단추가 창 밖으로 밀리면 안 된다.
    auto column = parts.Column(DetailGap);
    auto scroll = parts.Make<ui::ScrollView>();
    if (scroll) {
        scroll->SetClipToBounds(true);
        parts.Check(scroll->TryAddChild(column));
        parts.Add(card, scroll, {.maxSize = MaxDetailHeight});
    }

    for (const AgentChatFileChange& change : request.files) {
        auto diff = parts.Make<AssistantDiffView>(view_);
        if (diff) {
            parts.Check(diff->Build(change));
            parts.Add(column, diff);
        }
    }

    // 명령의 설명처럼 제목에 쓰지 않은 말이다. 바꿀 파일은 위에서 이미 보인다.
    const bool titleUsed = request.kind == AgentChatRequestKind::Other || !request.files.IsEmpty();
    if (!titleUsed && request.kind != AgentChatRequestKind::Question && !request.title.IsEmpty() &&
        request.title.View() != request.detail.View()) {
        parts.Add(column, parts.Paragraph(Text::FromValue(request.title.View()),
                                          AssistantStyle::Body(), AssistantStyle::Dim()));
    }

    parts.Check(detail_.TryAssign(request.detail.View()));
    if (detail_.IsEmpty() || !request.files.IsEmpty()) {
        return;
    }

    if (request.kind == AgentChatRequestKind::Plan) {
        auto plan = MakeAssistantMarkdown(view_, parts.Make<AssistantLinkDecorator>(view_));
        if (plan) {
            parts.Check(plan->SetMarkdown(Text::FromValue(detail_.View())));
        }

        parts.Add(column, plan);
        return;
    }

    parts.Add(column, parts.Box(ui::StyleBrush::RoundedBox(ui::ThemeSlot::Input, DetailRadius),
                                DetailPadding,
                                parts.Code(detail_.View().LeftBytesAtCodePoint(MaxShownBytes))));
    // 잘린 명령을 그대로 허락하면 안 되므로 남은 것이 있음을 말한다.
    if (detail_.ByteCount() > MaxShownBytes) {
        parts.Add(column, parts.Paragraph(Loc("EditorAgent.Request.Cut",
                                              "This is longer than shown here. Read the rest in "
                                              "the agent's own program before you allow it."),
                                          AssistantStyle::Small(),
                                          AssistantStyle::Slot(ui::ThemeSlot::Warning)));
    }
}

void AssistantRequestCard::AddQuestions(const AgentChatRequest& request,
                                        const SharedPtr<ui::VerticalStack>& column) noexcept {
    AssistantParts& parts = view_.parts;
    Allocator& allocator = parts.GetAllocator();
    for (usize index = 0; index < request.questions.Size(); ++index) {
        const AgentChatQuestion& asked = request.questions[index];
        Question question(allocator);
        question.multiple = asked.multiple;
        auto box = parts.Column(ButtonGap.y);
        parts.Add(box, parts.Paragraph(Text::FromValue(asked.text.View()), AssistantStyle::Body(),
                                       ui::ColorRef{ui::ColorSource::Foreground}));
        for (usize at = 0; at < asked.choices.Size(); ++at) {
            const AgentChatQuestion::Choice& choice = asked.choices[at];
            auto lines = parts.Column(ChoiceGap);
            parts.Add(lines,
                      parts.Paragraph(Text::FromValue(choice.name.View()), AssistantStyle::Strong(),
                                      ui::ColorRef{ui::ColorSource::Foreground}));
            if (!choice.note.IsEmpty()) {
                parts.Add(lines, parts.Paragraph(Text::FromValue(choice.note.View()),
                                                 AssistantStyle::Small(), AssistantStyle::Dim()));
            }

            auto button =
                parts.ButtonOf(lines, ChoiceStyle(false),
                               Delegate<void()>::CreateLambda(
                                   [this, index, at]() noexcept { PickChoice(index, at); }));
            if (!button) {
                return;
            }

            button->SetContentAlignment(ui::StackAlignment::Fill, ui::StackAlignment::Center);
            parts.Name(button, Text::FromValue(choice.name.View()));
            String name(allocator);
            parts.Check(name.TryAssign(choice.name.View()));
            parts.Check(question.names.TryPushBack(Move(name)));
            parts.Check(question.buttons.TryPushBack(button));
            parts.Check(question.picked.TryPushBack(false));
            parts.Add(box, button);
        }

        auto other = parts.TextBox(
            asked.choices.IsEmpty() ? Text(Loc("EditorAgent.Request.AnswerHint", "Your answer"))
                                    : Text(Loc("EditorAgent.Request.OtherHint", "Something else")));
        if (other) {
            other->Editor().SetOnTextChanged(Delegate<void(StringView)>::CreateLambda(
                [this, index](StringView) noexcept { WriteAnswer(index); }));
            other->Editor().SetOnKeyPreview(
                Delegate<ui::KeyReply(const ui::KeyEvent&)>::CreateLambda(
                    [this](const ui::KeyEvent& key) noexcept { return LeaveText(key, false); }));
        }

        question.other = other;
        parts.Add(box, other);
        parts.Add(column, box);
        parts.Check(questions_.TryPushBack(Move(question)));
    }
}

void AssistantRequestCard::PickChoice(usize question, usize choice) noexcept {
    Question& asked = questions_[question];
    for (usize index = 0; index < asked.picked.Size(); ++index) {
        if (index == choice) {
            asked.picked[index] = !asked.picked[index];
        } else if (!asked.multiple) {
            asked.picked[index] = false;
        }

        (void)asked.buttons[index]->SetStyle(ChoiceStyle(asked.picked[index]));
    }

    WriteAnswer(question);
}

void AssistantRequestCard::WriteAnswer(usize question) noexcept {
    const Question& asked = questions_[question];
    StringBuilder<256> text(view_.parts.GetAllocator());
    const auto add = [&text](StringView part) noexcept {
        if (!part.IsEmpty()) {
            text.Append(text.IsEmpty() ? StringView() : AnswerSeparator).Append(part);
        }
    };
    for (usize index = 0; index < asked.names.Size(); ++index) {
        add(asked.picked[index] ? asked.names[index].View() : StringView());
    }

    add(asked.other ? asked.other->Editor().GetText().TrimAscii() : StringView());
    if (text.Status()) {
        view_.actions.SetQuestionAnswer(request_, question, text.View());
    }
}

void AssistantRequestCard::AddAnswers(const AgentChatRequest& request,
                                      const SharedPtr<ui::VerticalStack>& column) noexcept {
    AssistantParts& parts = view_.parts;
    auto buttons = parts.Make<ui::WrapStack>();
    if (!buttons) {
        return;
    }

    buttons->SetUseAllottedSize(true);
    parts.Check(buttons->SetSpacing(ButtonGap));
    SharedPtr<ui::Element> rejectButton;
    SharedPtr<ui::Element> allowButton;
    for (usize index = 0; index < request.answers.Size(); ++index) {
        const AgentChatAnswer& answer = request.answers[index];
        // 명령에는 강조한 단추를 두지 않는다. 읽고 고르게 하려는 것이다.
        const bool primary = answer.role == AgentChatAnswerRole::AllowOnce &&
                             request.kind != AgentChatRequestKind::Command;
        auto button = parts.TextButton(
            AssistantText::AnswerName(request, answer), primary,
            Delegate<void()>::CreateLambda([this, index]() noexcept { Reply(index); }));
        if (!button) {
            return;
        }

        if (answer.role == AgentChatAnswerRole::Reject && !hasReject_) {
            hasReject_ = true;
            reject_ = index;
            rejectButton = button;
        } else if (answer.role == AgentChatAnswerRole::AllowOnce && !allowButton) {
            allowButton = button;
        }

        parts.Check(buttons->TryAddSlot(button, {}));
    }

    first_ = request.kind == AgentChatRequestKind::Command && rejectButton ? rejectButton
             : allowButton                                                 ? allowButton
                                                                           : rejectButton;
    const bool takesReason = hasReject_ && request.kind != AgentChatRequestKind::Question;
    if (takesReason) {
        const Text name =
            Loc("EditorAgent.Request.Why", "Tell the agent why or what to do instead");
        whyIcon_ = parts.Icon(ui::icons::ChevronDown, AssistantStyle::ChevronSize,
                              ui::ColorRef{ui::ColorSource::Foreground});
        why_ = parts.ButtonOf(whyIcon_, AssistantStyle::PlainButton(AssistantStyle::ChipRadius),
                              Delegate<void()>::CreateLambda([this]() noexcept {
                                  ShowReason(reason_->GetVisibility() == ui::Visibility::Collapsed);
                              }));
        if (why_ && buttons) {
            why_->SetDesiredSize({WhySize, WhySize});
            parts.Name(why_, name);
            parts.ToolTip(why_, name);
            parts.Check(buttons->TryAddSlot(why_, {}));
        }

        reasonBox_ = parts.TextBox(
            Loc("EditorAgent.Request.WhyHint", "What to do instead. Enter sends it."));
        if (reasonBox_) {
            reasonBox_->Editor().SetOnKeyPreview(
                Delegate<ui::KeyReply(const ui::KeyEvent&)>::CreateLambda(
                    [this](const ui::KeyEvent& key) noexcept { return LeaveText(key, true); }));
            reasonBox_->Editor().SetOnTextCommitted(
                Delegate<void(StringView, ui::TextCommitReason)>::CreateLambda(
                    [this](StringView, ui::TextCommitReason reason) noexcept {
                        if (reason == ui::TextCommitReason::Enter) {
                            Reply(reject_);
                        }
                    }));
        }

        reason_ = parts.Pad({}, reasonBox_);
        if (reason_) {
            reason_->SetVisibility(ui::Visibility::Collapsed);
        }
    }

    parts.Add(column, buttons);
    parts.Add(column, reason_);
}

void AssistantRequestCard::ShowReason(bool shown) noexcept {
    reason_->SetVisibility(shown ? ui::Visibility::Visible : ui::Visibility::Collapsed);
    view_.parts.SetIcon(whyIcon_, shown ? ui::icons::ChevronUp : ui::icons::ChevronDown,
                        AssistantStyle::ChevronSize, ui::ColorRef{ui::ColorSource::Foreground});
    // 열면 바로 적을 수 있고, 닫으면 연 단추로 돌아간다.
    if (ui::Application* const application = ui::Application::Find(*this)) {
        const uint32 user = application->LastInputUser();
        static_cast<void>(shown ? application->SetFocus(user, reasonBox_->Editor())
                                : application->SetFocus(user, why_));
    }
}

ui::KeyReply AssistantRequestCard::LeaveText(const ui::KeyEvent& key, bool isReason) noexcept {
    if (key.input.type != input::InputEventType::KeyDown || key.chord.key != input::Key::Escape) {
        return ui::KeyReply::Unhandled();
    }

    if (isReason) {
        ShowReason(false);
    } else if (ui::Application* const application = ui::Application::Find(*this);
               application != nullptr && first_) {
        static_cast<void>(application->SetFocus(key.user, first_));
    }

    return ui::KeyReply::Handled();
}

void AssistantRequestCard::Reply(usize answer) noexcept {
    // 답한 카드는 다음 프레임에 사라진다. 그 사이에 한 번 더 눌러도 다른 물음에 답하지 않는다.
    if (answered_) {
        return;
    }

    answered_ = true;
    const bool rejects = hasReject_ && answer == reject_;
    view_.actions.Answer(request_, answer,
                         rejects && reasonBox_ ? reasonBox_->Editor().GetText().TrimAscii()
                                               : StringView());
}

ui::KeyReply AssistantRequestCard::OnKeyEvent(const ui::KeyEvent& key) noexcept {
    if (key.input.type == input::InputEventType::KeyDown && key.chord.key == input::Key::Escape &&
        hasReject_) {
        Reply(reject_);
        return ui::KeyReply::Handled();
    }

    return AssistantBlock::OnKeyEvent(key);
}

} // namespace rocks::editor
