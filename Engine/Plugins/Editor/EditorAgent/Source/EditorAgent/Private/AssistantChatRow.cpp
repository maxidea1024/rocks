#include "AssistantChatRow.h"

#include "AssistantStyle.h"
#include "AssistantText.h"

#include <Core/Move.h>
#include <Localization/Loc.h>
#include <ToolElements/Controls/InlineEditableText.h>
#include <UiCore/Geometry.h>
#include <UiCore/KeyEvent.h>
#include <UiCore/Styles/CoreIcons.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Controls/Button.h>
#include <UiFramework/Controls/EditableTextBox.h>
#include <UiFramework/Layout/HorizontalStack.h>
#include <UiFramework/Layout/SizeBox.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiFramework/Text/TextLabel.h>

namespace rocks::editor {

namespace {

constexpr Vec4 RowPadding{8, 0, 3, 0};
constexpr Vec4 NarrowPadding{7.5f, 0, 5, 0};
constexpr float RowGap = 6.0f;
// 이름을 바꾸는 칸의 안쪽 여백이다. 칸이 그만큼 왼쪽에서 시작해 글자가 제자리에 있다.
constexpr float RenameInset = 6.0f;
constexpr float NarrowRowGap = 1.0f;
constexpr float NarrowMarkGap = 3.0f;
constexpr Vec4 RowMargin{AssistantStyle::SidebarMargin, 0, AssistantStyle::SidebarMargin, 0};
constexpr Vec4 NarrowRowMargin{AssistantStyle::NarrowRowMargin, 0, AssistantStyle::NarrowRowMargin,
                               0};
constexpr float MarkSize = 12.0f;
constexpr float DotSize = 7.0f;
constexpr float MoreSize = 19.0f;
constexpr usize MaxTitleLetters = 200;

ui::ButtonStyle RowStyle(bool selected) noexcept {
    ui::ButtonStyle style =
        selected ? AssistantStyle::FilledButton(ui::ThemeSlot::Primary, ui::ThemeSlot::PrimaryHover,
                                                AssistantStyle::ChatRowRadius)
                 : AssistantStyle::PlainButton(AssistantStyle::ChatRowRadius);
    style.normalForeground = AssistantStyle::Bright();
    if (selected) {
        style.normalForeground = AssistantStyle::Slot(ui::ThemeSlot::White);
        style.hoveredForeground = style.normalForeground;
        style.pressedForeground = style.normalForeground;
    }

    return style;
}

} // namespace

AssistantChatRow::AssistantChatRow(Allocator& allocator, AssistantParts& parts,
                                   AssistantChatActions& actions) noexcept
    : Frame(allocator), parts_(parts), actions_(actions), id_(allocator), title_(allocator) {
}

AssistantChatRow::~AssistantChatRow() noexcept = default;

Result<void> AssistantChatRow::Build(StringView id) noexcept {
    parts_.Check(id_.TryAssign(id));
    icon_ = parts_.Icon(assistant_icons::Mode, MarkSize, AssistantStyle::Dim());
    spinner_ = parts_.Spinner(MarkSize);
    name_ = parts_.Make<ui::InlineEditableText>(parts_.Shaper(), parts_.GetPlatform());
    if (name_) {
        parts_.Check(name_->Initialize(
            {.fontSize = AssistantStyle::BodySize,
             .readOnly = true,
             .maximumLength = MaxTitleLetters,
             .delayedLeftClickEntersEditMode = false,
             .onTextCommitted = Delegate<void(StringView, ui::TextCommitReason)>::CreateLambda(
                 [this](StringView text, ui::TextCommitReason reason) noexcept {
                     // 비우면 다시 저절로 정한 제목이 된다.
                     if (reason != ui::TextCommitReason::Cleared && text != title_.View()) {
                         actions_.RenameChat(id_.View(), text.TrimAscii());
                     }
                 }),
             .onExitEditingMode = Delegate<void()>::CreateLambda([this]() noexcept {
                 name_->SetReadOnly(true);
                 ArrangeRow();
                 ShowMore();
             })}));
        if (name_->Box() != nullptr) {
            ui::EditableTextBoxStyle box = ui::DefaultEditableTextBoxStyle();
            box.padding.x = RenameInset;
            box.padding.z = RenameInset;
            parts_.Check(name_->Box()->SetStyle(box));
        }

        parts_.Check(ui::EnableEllipsis(*name_->Label(), parts_.GetAllocator(), parts_.Shaper(),
                                        AssistantStyle::Body()));
    }

    narrowName_ =
        parts_.Label(Text(), AssistantStyle::Body(), ui::ColorRef{ui::ColorSource::Foreground});
    if (narrowName_) {
        narrowName_->SetOverflow(ui::TextOverflow::Fade);
    }

    agent_ = parts_.Label(Text(), AssistantStyle::Small(), AssistantStyle::Faint());
    // 고른 줄의 파란 바탕 위에도 놓인다.
    ui::ButtonStyle moreStyle = AssistantStyle::PlainButton(AssistantStyle::ChipRadius);
    moreStyle.normalForeground = AssistantStyle::Slot(ui::ThemeSlot::White);
    more_ = parts_.MenuButton(parts_.Icon(assistant_icons::More, AssistantStyle::IconSize,
                                          ui::ColorRef{ui::ColorSource::Foreground}),
                              moreStyle, ui::MenuPlacement::Below,
                              /*checksAtEnd*/ false,
                              ui::MenuFill::CreateRaw(this, &AssistantChatRow::FillMenu));
    context_ = parts_.ContextMenu(ui::MenuFill::CreateRaw(this, &AssistantChatRow::FillMenu));
    const Text more = Loc("EditorAgent.Chats.More", "Chat options");
    parts_.Name(more_, more);
    parts_.ToolTip(more_, more);

    row_ = parts_.Row(RowGap);
    const ui::StackSlot middle{.alignment = ui::StackAlignment::Center};
    ui::StackSlot wide = ui::Fill(1);
    wide.alignment = ui::StackAlignment::Center;
    parts_.Add(row_, icon_, middle);
    parts_.Add(row_, spinner_, middle);
    parts_.Add(row_, name_, wide);
    parts_.Add(row_, narrowName_, wide);
    parts_.Add(row_, agent_, middle);
    parts_.Add(row_, more_, middle);
    parts_.Add(row_, context_);
    button_ = parts_.ButtonOf(
        parts_.Sized(0, AssistantStyle::ChatRowHeight, row_), RowStyle(false),
        Delegate<void()>::CreateLambda([this]() noexcept { actions_.OpenChat(id_.View()); }));
    if (!parts_.IsGood()) {
        return parts_.Take();
    }

    button_->SetContentAlignment(ui::StackAlignment::Fill, ui::StackAlignment::Center);
    // 여는 동안에도 ⋮가 사라지지 않아야 메뉴가 제자리에 남는다.
    more_->SetOnOpenChanged(
        Delegate<void(bool)>::CreateLambda([this](bool) noexcept { ShowMore(); }));
    parts_.Check(SetStyleBrush(ui::StyleBrush::None()));
    parts_.Check(TryAddChild(button_));
    return parts_.Take();
}

AssistantChatRow::Mark AssistantChatRow::MarkOf(const AgentChatSession& chat) noexcept {
    const AgentChat* const talk = chat.Chat();
    if (talk == nullptr) {
        return Mark::None;
    }

    return !talk->Requests().IsEmpty() ? Mark::Asks
           : talk->IsWorking()         ? Mark::Works
           : talk->IsUnseen()          ? Mark::Unseen
                                       : Mark::None;
}

Result<void> AssistantChatRow::Refresh(const AgentChatSession& chat, const Shown& shown) noexcept {
    const Text title = AssistantText::ChatTitle(chat);
    String said(parts_.GetAllocator());
    parts_.Check(ResolveDisplayText(title, said));
    const Mark mark = MarkOf(chat);
    const bool renamed = said.View() != title_.View();
    const bool arranged = !drawn_ || shown.selected != shown_.selected ||
                          shown.narrow != shown_.narrow || shown.tellsAgent != shown_.tellsAgent;
    pinned_ = chat.Record().pinned;
    if ((!drawn_ || renamed) && !IsRenaming()) {
        parts_.Check(name_->SetText(said.View()));
        parts_.SetText(narrowName_, title, AssistantStyle::Body());
        parts_.Name(button_, title);
        title_ = Move(said);
    }

    if (arranged) {
        shown_ = shown;
        parts_.Check(button_->SetStyle(RowStyle(shown.selected)));
        parts_.Check(SetPadding(shown.narrow ? NarrowRowMargin : RowMargin));
        more_->SetDesiredSize({MoreSize, MoreSize});
        agent_->SetVisibility(shown.tellsAgent && !shown.narrow ? ui::Visibility::HitTestInvisible
                                                                : ui::Visibility::Collapsed);
        parts_.SetText(agent_, Text::FromValue(chat.Record().agent.View()),
                       AssistantStyle::Small());
    }

    if (arranged || renamed) {
        // 펼친 줄은 이름이 잘렸을 때만 이름 자신이 툴팁을 보인다.
        parts_.ToolTip(button_, shown.narrow ? title.Clone() : Text());
    }

    if (arranged || mark != mark_) {
        ShowMark(mark);
    }

    drawn_ = true;
    if (renames_) {
        renames_ = false;
        const ui::Application* const application = ui::Application::Find(*this);
        name_->SetReadOnly(false);
        name_->EnterEditingMode(application != nullptr ? application->LastInputUser() : 0);
        // 시작하지 못했으면 누름을 가로채지 않게 되돌린다.
        name_->SetReadOnly(!name_->IsInEditMode());
    }

    ArrangeRow();
    ShowMore();
    return parts_.Take();
}

void AssistantChatRow::ArrangeRow() noexcept {
    Vec4 padding = shown_.narrow ? NarrowPadding : RowPadding;
    float gap = !shown_.narrow ? RowGap : mark_ == Mark::None ? NarrowRowGap : NarrowMarkGap;
    if (IsRenaming() && !shown_.narrow) {
        (mark_ == Mark::None ? padding.x : gap) -= RenameInset;
    }

    parts_.Check(button_->SetContentPadding(padding));
    parts_.Check(row_->SetSpacing(gap));
}

void AssistantChatRow::ShowMark(Mark mark) noexcept {
    mark_ = mark;
    const bool works = mark == Mark::Works;
    const bool draws = mark == Mark::Asks || mark == Mark::Unseen;
    spinner_->SetVisibility(works ? ui::Visibility::HitTestInvisible : ui::Visibility::Collapsed);
    icon_->SetVisibility(draws ? ui::Visibility::HitTestInvisible : ui::Visibility::Collapsed);
    name_->SetVisibility(shown_.narrow ? ui::Visibility::Collapsed : ui::Visibility::Visible);
    if (mark == Mark::Asks) {
        parts_.SetIcon(icon_, assistant_icons::Mode, MarkSize,
                       AssistantStyle::Slot(ui::ThemeSlot::Warning));
    } else if (mark == Mark::Unseen) {
        // 고른 줄의 바탕이 Primary이므로 그 위에서는 흰 점이다.
        icon_->SetDesiredSize({DotSize, DotSize});
        parts_.Check(icon_->SetStyleBrush(ui::StyleBrush::RoundedBox(
            shown_.selected ? ui::ThemeSlot::White : ui::ThemeSlot::Primary, DotSize * 0.5f)));
    }
}

void AssistantChatRow::ShowMore() noexcept {
    // 좁은 줄에는 표시와 ⋮와 글자가 모두 들어가지 않는다. 표시가 있으면 고른 줄도 어느 대화인지
    // 앞 글자로 알리고, ⋮는 올렸을 때 나온다.
    const bool rests = shown_.selected && !(shown_.narrow && mark_ != Mark::None);
    const bool shows = !IsRenaming() && (rests || hovers_ > 0 || more_->IsOpen());
    more_->SetVisibility(shows ? ui::Visibility::Visible : ui::Visibility::Collapsed);
    narrowName_->SetVisibility(shown_.narrow && (mark_ == Mark::None || !shows)
                                   ? ui::Visibility::HitTestInvisible
                                   : ui::Visibility::Collapsed);
}

bool AssistantChatRow::IsRenaming() const noexcept {
    return name_ && name_->IsInEditMode();
}

void AssistantChatRow::StartRenaming() noexcept {
    // 메뉴가 닫히면서 초점을 돌려주므로 다음 프레임에 시작한다. 좁은 줄에는 쓸 자리가 없다.
    renames_ = true;
    if (shown_.narrow) {
        actions_.ShowChats(true);
    }

    actions_.RefreshChats();
}

Result<void> AssistantChatRow::FillMenu(ui::MenuBuilder& menu) noexcept {
    menu.AddEntry(Loc("EditorAgent.Chats.Rename", "Rename"),
                  {.execute = Delegate<void()>::CreateRaw(this, &AssistantChatRow::StartRenaming),
                   .icon = ui::icons::Edit},
                  ui::KeyChord{.key = input::Key::F2});
    menu.AddEntry(pinned_ ? Text(Loc("EditorAgent.Chats.Unpin", "Unpin"))
                          : Text(Loc("EditorAgent.Chats.Pin", "Pin")),
                  {.execute = Delegate<void()>::CreateLambda(
                       [this]() noexcept { actions_.PinChat(id_.View(), !pinned_); }),
                   .icon = assistant_icons::Pin});
    menu.AddEntry(Loc("EditorAgent.Chats.Find", "Find in Chat"),
                  {.execute = Delegate<void()>::CreateLambda(
                       [this]() noexcept { actions_.FindInChat(id_.View()); }),
                   .icon = assistant_icons::Search},
                  ui::KeyChord{.key = input::Key::F, .control = true});
    menu.AddEntry(Loc("EditorAgent.Chats.CopyMarkdown", "Copy as Markdown"),
                  {.execute = Delegate<void()>::CreateLambda(
                       [this]() noexcept { actions_.CopyChat(id_.View()); }),
                   .icon = ui::icons::Copy});
    menu.AddSeparator();
    menu.AddEntry(Loc("EditorAgent.Chats.Delete", "Delete"),
                  {.execute = Delegate<void()>::CreateLambda(
                       [this]() noexcept { actions_.DeleteChat(id_.View()); }),
                   .icon = ui::icons::Delete},
                  ui::KeyChord{.key = input::Key::Delete});
    return Result<void>::Success();
}

ui::KeyReply AssistantChatRow::OnKeyEvent(const ui::KeyEvent& key) noexcept {
    if (key.input.type == input::InputEventType::KeyDown && !IsRenaming()) {
        if (key.chord == ui::KeyChord{.key = input::Key::F2}) {
            StartRenaming();
            return ui::KeyReply::Handled();
        }

        if (key.chord == ui::KeyChord{.key = input::Key::Delete}) {
            actions_.DeleteChat(id_.View());
            return ui::KeyReply::Handled();
        }
    }

    return Frame::OnKeyEvent(key);
}

ui::PointerReply AssistantChatRow::OnPointerEvent(const ui::PointerEvent& event) noexcept {
    if (event.type != ui::PointerEventType::Down || event.button != input::MouseButton::Right) {
        return Frame::OnPointerEvent(event);
    }

    ui::AffineTransform2D inverse;
    if (context_->GetGeometry().render.TryInverse(inverse)) {
        // 열지 못한 까닭은 메뉴가 남긴다.
        static_cast<void>(
            context_->OpenAt(inverse.Apply(event.position), event.userId, ui::FocusCause::Pointer));
    }

    return {.handled = true};
}

void AssistantChatRow::OnMouseEnter(uint32) noexcept {
    ++hovers_;
    ShowMore();
}

void AssistantChatRow::OnMouseLeave(uint32) noexcept {
    hovers_ -= hovers_ > 0 ? 1 : 0;
    ShowMore();
}

} // namespace rocks::editor
