#include "AssistantComposer.h"

#include "AssistantChips.h"
#include "AssistantComposerBar.h"
#include "AssistantInput.h"
#include "AssistantLayout.h"
#include "AssistantMentionList.h"
#include "AssistantStyle.h"

#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <Core/Text/StringBuilder.h>
#include <Localization/Loc.h>
#include <UiCore/KeyEvent.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Controls/EditableText.h>
#include <UiFramework/Layout/VerticalStack.h>

namespace rocks::editor {

namespace {

constexpr float ChipsGap = 10.0f;
// 빈 칸의 높이가 104가 되게 한다(위 20 + 글 한 줄 + 사이 + 아래 줄 29 + 아래 13).
constexpr float BarGap = 18.0f;
// 아래 줄은 상자의 끝에 더 가깝고, 글은 그 줄의 첫 아이콘에 맞춘다.
constexpr Vec4 BoxPadding{AssistantStyle::ComposerPadding - AssistantComposerBar::TextInset,
                          AssistantStyle::ComposerPadding, 12, 13};
constexpr float TextRight = AssistantStyle::ComposerPadding - BoxPadding.z;

ui::StyleBrush BoxBrush(bool focused) noexcept {
    return ui::StyleBrush::RoundedBox(ui::ThemeSlot::Panel, AssistantStyle::ComposerRadius,
                                      focused ? ui::ThemeSlot::Hover2 : ui::ThemeSlot::Dropdown,
                                      AssistantStyle::Outline);
}

} // namespace

AssistantComposer::AssistantComposer(Allocator& allocator, AssistantParts& parts,
                                     AssistantComposerActions& actions) noexcept
    : Frame(allocator), parts_(parts), actions_(actions), mentions_(allocator) {
}

AssistantComposer::~AssistantComposer() noexcept = default;

Result<void> AssistantComposer::Build() noexcept {
    using Remove = AssistantChips::Remove;
    chips_ = parts_.Make<AssistantChips>(parts_, Remove::CreateLambda([this](usize index) noexcept {
                                             actions_.RemoveAttachment(index);
                                         }));
    input_ = parts_.Make<AssistantInput>();
    bar_ = parts_.Make<AssistantComposerBar>(parts_, actions_);
    mentionList_ = parts_.Make<AssistantMentionList>(
        parts_, AssistantMentionList::Pick::CreateRaw(this, &AssistantComposer::PickMention));
    if (!parts_.IsGood()) {
        return parts_.Take();
    }

    parts_.Check(chips_->Build());
    parts_.Check(input_->Build(parts_));
    parts_.Check(bar_->Build());
    parts_.Check(mentionList_->Build());
    auto column = parts_.Column();
    ui::StackSlot text{
        .after = ChipsGap, .crossBefore = AssistantComposerBar::TextInset, .crossAfter = TextRight};
    parts_.Add(column, chips_, text);
    text.after = 0;
    parts_.Add(column, input_, text);
    parts_.Add(column, bar_, {.before = BarGap});
    if (!parts_.IsGood()) {
        return parts_.Take();
    }

    ui::EditableText& editor = input_->Editor();
    editor.SetPasteFallback(
        Delegate<bool()>::CreateLambda([this]() noexcept { return actions_.CanPastePicture(); }),
        Delegate<void()>::CreateLambda([this]() noexcept { actions_.PastePicture(); }));
    editor.SetOnKeyPreview(Delegate<ui::KeyReply(const ui::KeyEvent&)>::CreateRaw(
        this, &AssistantComposer::PreviewKey));
    editor.SetOnTextChanged(
        Delegate<void(StringView)>::CreateRaw(this, &AssistantComposer::OnTextChanged));
    parts_.Check(SetPadding(BoxPadding));
    parts_.Check(TryAddChild(column));
    ShowOutline();
    return parts_.Take();
}

void AssistantComposer::ShowOutline() noexcept {
    parts_.Check(SetStyleBrush(BoxBrush(focused_)));
}

Result<void> AssistantComposer::Refresh(const Shown& shown) noexcept {
    shown_ = shown;
    if (!hinted_ || shown.fresh != fresh_) {
        hinted_ = true;
        fresh_ = shown.fresh;
        parts_.Check(input_->Editor().SetHintText(
            fresh_ ? Text(Loc("EditorAgent.Composer.FirstHint", "What can I do for you?"))
                   : Text(Loc("EditorAgent.Composer.NextHint", "What should I do next?"))));
    }

    if (readsDraft_) {
        readsDraft_ = false;
        recalled_ = 0;
        parts_.Check(input_->SetText(shown.chat != nullptr ? shown.chat->Draft().text.View()
                                                           : StringView()));
        parts_.Check(mentionList_->Show({}));
    }

    const Span<const AgentChatAttachment> attached = shown.chat != nullptr
                                                         ? shown.chat->Draft().attachments.View()
                                                         : Span<const AgentChatAttachment>();
    input_->Editor().SetReadOnly(!shown.open);
    parts_.Check(chips_->Show(shown.selection, attached));
    const bool maySend =
        shown.open && (!input_->Text().TrimAscii().IsEmpty() || !attached.IsEmpty());
    parts_.Check(bar_->Refresh(shown.chat, maySend));
    return parts_.Take();
}

void AssistantComposer::ForgetChat() noexcept {
    shown_.chat = nullptr;
    shown_.open = false;
    bar_->ForgetChat();
}

void AssistantComposer::Focus() noexcept {
    if (ui::Application* const application = ui::Application::Find(*this)) {
        // 초점을 주지 못해도 칸은 보이므로 누르면 된다.
        static_cast<void>(application->SetFocus(application->LastInputUser(), input_->Editor()));
    }
}

void AssistantComposer::OnTextChanged(StringView text) noexcept {
    recalled_ = 0;
    actions_.DraftChanged(text);
    FindMentions();
}

void AssistantComposer::FindMentions() noexcept {
    const AssistantInput::Word word = input_->MentionWord();
    mentions_.Clear();
    if (word.found) {
        actions_.SearchMentions(
            input_->Text().SliceBytes(word.begin + 1, word.end - word.begin - 1), mentions_);
    }

    parts_.Check(mentionList_->Show(mentions_.View()));
}

void AssistantComposer::PickMention(usize index) noexcept {
    const AssistantInput::Word word = input_->MentionWord();
    if (!word.found || index >= mentions_.Size()) {
        return;
    }

    const AssistantMention& mention = mentions_[index];
    StringBuilder<128> name(parts_.GetAllocator());
    name.Append(mention.name.View()).Append(" ");
    if (parts_.Check(name.Status()) &&
        parts_.Check(input_->Replace(word.begin, word.end, name.View()))) {
        actions_.AddMention(mention);
        actions_.DraftChanged(input_->Text());
    }

    mentions_.Clear();
    parts_.Check(mentionList_->Show({}));
}

bool AssistantComposer::Recall(bool older) noexcept {
    const usize next = older ? recalled_ + 1 : recalled_ - 1;
    const StringView text = next == 0 ? StringView() : actions_.SentMessage(next - 1);
    if (next > 0 && text.IsEmpty()) {
        return false;
    }

    if (parts_.Check(input_->SetText(text))) {
        actions_.DraftChanged(input_->Text());
        recalled_ = next;
    }

    return true;
}

ui::KeyReply AssistantComposer::PreviewMentionKey(const ui::KeyChord& chord) noexcept {
    if (chord == ui::KeyChord{.key = input::Key::Down}) {
        mentionList_->Move(1);
    } else if (chord == ui::KeyChord{.key = input::Key::Up}) {
        mentionList_->Move(-1);
    } else if (chord == ui::KeyChord{.key = input::Key::Enter} ||
               chord == ui::KeyChord{.key = input::Key::Tab}) {
        PickMention(mentionList_->Chosen());
    } else if (chord == ui::KeyChord{.key = input::Key::Escape}) {
        parts_.Check(mentionList_->Show({}));
    } else {
        return ui::KeyReply::Unhandled();
    }

    return ui::KeyReply::Handled();
}

ui::KeyReply AssistantComposer::PreviewKey(const ui::KeyEvent& key) noexcept {
    if (key.input.type != input::InputEventType::KeyDown) {
        return ui::KeyReply::Unhandled();
    }

    const ui::KeyChord& chord = key.chord;
    if (mentionList_->IsShown()) {
        if (const ui::KeyReply picked = PreviewMentionKey(chord); picked.IsHandled()) {
            return picked;
        }
    }

    if (chord.key == input::Key::Enter || chord.key == input::Key::NumpadEnter) {
        const bool sends =
            shown_.sendKey == AgentChatSendKey::Enter ? !chord.shift && !chord.alt : chord.control;
        if (!sends) {
            return ui::KeyReply::Unhandled();
        }

        if (!key.input.repeat) {
            actions_.Submit();
        }

        return ui::KeyReply::Handled();
    }

    if (chord == ui::KeyChord{.key = input::Key::Escape} && shown_.chat != nullptr &&
        shown_.chat->IsWorking()) {
        if (!key.input.repeat) {
            actions_.StopWork();
        }

        return ui::KeyReply::Handled();
    }

    const bool empty = input_->Text().IsEmpty();
    if (empty && chord == ui::KeyChord{.key = input::Key::Tab} && actions_.FocusRequest(key.user)) {
        return ui::KeyReply::Handled();
    }

    // 부른 말을 고치지 않았으면 계속 앞뒤로 넘긴다.
    if ((empty || recalled_ > 0) && chord == ui::KeyChord{.key = input::Key::Up} && Recall(true)) {
        return ui::KeyReply::Handled();
    }

    if (recalled_ > 0 && chord == ui::KeyChord{.key = input::Key::Down} && Recall(false)) {
        return ui::KeyReply::Handled();
    }

    return ui::KeyReply::Unhandled();
}

float AssistantComposer::FitHeight(float width, float panelHeight, bool hasFloats) noexcept {
    const float height = MeasureForWidth(width).y;
    // 글이 한 줄일 때의 높이다. 줄 수를 바꿔 재지 않고 글이 차지한 높이를 뺀다.
    const float line = input_->LineHeight();
    const float oneLine = height - input_->MeasuredHeight() + math::Ceil(line);
    const usize lines = AssistantLayout::InputLines(panelHeight, oneLine, line, hasFloats);
    if (lines == input_->MaxLines()) {
        return height;
    }

    input_->SetMaxLines(lines);
    return MeasureForWidth(width).y;
}

void AssistantComposer::OnFocusWithinChanged(uint32 user, bool within) noexcept {
    Frame::OnFocusWithinChanged(user, within);
    focused_ = within;
    ShowOutline();
    if (!within) {
        parts_.Check(mentionList_->Show({}));
    }
}

ui::PointerReply AssistantComposer::OnPointerEvent(const ui::PointerEvent& event) noexcept {
    // 칸의 빈 곳을 눌러도 글을 쓸 수 있다.
    if (event.type == ui::PointerEventType::Down && event.button == input::MouseButton::Left) {
        Focus();
        return {.handled = true};
    }

    return Frame::OnPointerEvent(event);
}

} // namespace rocks::editor
