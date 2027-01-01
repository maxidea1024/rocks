#include "AssistantSidebar.h"

#include "AssistantChatRow.h"
#include "AssistantStyle.h"

#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <Localization/Loc.h>
#include <UiCore/Styles/CoreIcons.h>
#include <UiCore/Styles/EditableTextStyle.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Controls/Button.h>
#include <UiFramework/Controls/EditableText.h>
#include <UiFramework/Controls/EditableTextBox.h>
#include <UiFramework/Controls/SearchBox.h>
#include <UiFramework/Layout/HorizontalStack.h>
#include <UiFramework/Layout/SizeBox.h>
#include <UiFramework/Layout/VerticalStack.h>
#include <UiFramework/Scrolling/ScrollView.h>
#include <UiFramework/Text/TextLabel.h>

namespace rocks::editor {

namespace {

constexpr float Margin = AssistantStyle::SidebarMargin;
constexpr float ToolHeight = AssistantStyle::AgentButtonHeight;
constexpr float ToolGap = AssistantStyle::SidebarRowStep - ToolHeight;
constexpr float ContentGap = 7.0f;
constexpr float NarrowContentGap = 3.0f;
constexpr Vec4 ToolPadding{6, 0, 7, 0};
// 접힌 옆줄에서 글자가 줄의 앞 글자와 나란하고, 넘치는 끝은 줄의 바탕이 끝나는 자리에서 흐려진다.
constexpr Vec4 HeadingPadding{11, 15.5f, AssistantStyle::NarrowRowMargin, 2};
constexpr Vec4 NothingPadding{14, 15.5f, Margin, 4};
constexpr float ToolIcon = 18.0f;
// 펼친 옆줄의 찾기 칸은 단추의 간격보다 이만큼 내려온다. 접힌 옆줄은 같은 만큼을 찾기 단추의 밑에
// 두어, 펼치거나 접을 때 대화 줄이 오르내리지 않는다.
constexpr float SearchDrop = 4.0f;
constexpr float SearchRest = SearchDrop + AssistantStyle::SearchHeight - ToolHeight;
constexpr float RowGap = 2.0f;
constexpr float SearchRadius = AssistantStyle::SearchHeight * 0.5f;
// 둥근 끝에 돋보기가 닿지 않게 한다.
constexpr float SearchIconMargin = 10.0f;

} // namespace

AssistantSidebar::AssistantSidebar(Allocator& allocator, AssistantParts& parts,
                                   AgentChatLibrary& library, const AgentChatSelection& agents,
                                   AssistantChatActions& actions) noexcept
    : Frame(allocator), parts_(parts), library_(library), agents_(agents), actions_(actions),
      rows_(allocator), groups_(allocator) {
}

AssistantSidebar::~AssistantSidebar() noexcept = default;

SharedPtr<ui::Button> AssistantSidebar::ToolRow(ui::VectorImageKey icon, const Text& name,
                                                SharedPtr<ui::TextLabel>& label,
                                                AssistantParts::Click&& onClicked) noexcept {
    auto row = parts_.Row(ContentGap);
    const ui::StackSlot middle{.alignment = ui::StackAlignment::Center};
    ui::StackSlot wide = ui::Fill(1);
    wide.alignment = ui::StackAlignment::Center;
    label = parts_.Label(name, AssistantStyle::Body(), ui::ColorRef{ui::ColorSource::Foreground});
    // 단추의 글자색을 따른다. 평소에는 흐리고 올리면 밝다.
    parts_.Add(row, parts_.Icon(icon, ToolIcon, ui::ColorRef{ui::ColorSource::Foreground}), middle);
    parts_.Add(row, label, wide);
    ui::ButtonStyle style = AssistantStyle::PlainButton(AssistantStyle::ChipRadius);
    auto button = parts_.ButtonOf(parts_.Sized(0, ToolHeight, row), style, Move(onClicked));
    if (button) {
        parts_.Check(button->SetContentPadding(ToolPadding));
        parts_.Name(button, name);
        parts_.ToolTip(button, name);
    }

    return button;
}

Result<void> AssistantSidebar::Build() noexcept {
    auto column = parts_.Column();
    const ui::StackSlot middle{.alignment = ui::StackAlignment::Center};
    ui::StackSlot wide = ui::Fill(1);
    wide.alignment = ui::StackAlignment::Center;

    auto agent = parts_.Row(NarrowContentGap);
    agentName_ =
        parts_.Label(Text(), AssistantStyle::Strong(), ui::ColorRef{ui::ColorSource::Foreground});
    ui::StackSlot name = wide;
    name.before = ContentGap - NarrowContentGap;
    parts_.Add(agent,
               parts_.Icon(assistant_icons::Agent, AssistantStyle::IconSize,
                           ui::ColorRef{ui::ColorSource::Foreground}),
               middle);
    parts_.Add(agent, agentName_, name);
    parts_.Add(agent,
               parts_.Icon(ui::icons::ChevronDown, AssistantStyle::ChevronSize,
                           ui::ColorRef{ui::ColorSource::Foreground}),
               middle);
    agent_ = parts_.MenuButton(parts_.Sized(0, ToolHeight, agent),
                               AssistantStyle::FilledButton(ui::ThemeSlot::Dropdown,
                                                            ui::ThemeSlot::Hover,
                                                            AssistantStyle::ChipRadius),
                               ui::MenuPlacement::Below, /*checksAtEnd*/ true,
                               ui::MenuFill::CreateRaw(this, &AssistantSidebar::FillAgents));
    new_ = ToolRow(assistant_icons::NewChat, Loc("EditorAgent.Chats.New", "New Chat"), newName_,
                   Delegate<void()>::CreateLambda([this]() noexcept { actions_.NewChat(); }));
    searchButton_ =
        ToolRow(assistant_icons::Search, Loc("EditorAgent.Chats.Search", "Search chats"),
                searchName_, Delegate<void()>::CreateLambda([this]() noexcept {
                    actions_.ShowChats(true);
                    SearchSoon();
                }));

    search_ = parts_.Make<ui::SearchBox>(parts_.Shaper(), parts_.GetPlatform());
    if (search_) {
        parts_.Check(search_->Initialize({.hint = Loc("EditorAgent.Chats.Search", "Search chats"),
                                          .fontSize = AssistantStyle::BodySize,
                                          .onTextChanged = Delegate<void(StringView)>::CreateLambda(
                                              [this](StringView text) noexcept {
                                                  library_.SetSearch(text);
                                                  limit_ = RowStep;
                                              })}));
        // 알약 모양이다.
        ui::SearchBoxStyle style = search_->GetStyle();
        style.imagePadding.x = SearchIconMargin;
        ui::EditableTextBoxStyle& box = style.textBox;
        box.normal = ui::StyleBrush::RoundedBox(ui::ThemeSlot::Input, SearchRadius);
        box.hovered = box.normal;
        box.focused = ui::StyleBrush::RoundedBox(ui::ThemeSlot::Input, SearchRadius,
                                                 ui::ThemeSlot::Hover2, AssistantStyle::Outline);
        parts_.Check(search_->SetStyle(style));
    }

    searchBar_ = parts_.Sized(0, AssistantStyle::SearchHeight, search_);
    list_ = parts_.Column(RowGap);
    nothing_ = parts_.Pad(NothingPadding,
                          parts_.Paragraph(Loc("EditorAgent.Chats.Nothing", "No chats found"),
                                           AssistantStyle::Body(), AssistantStyle::Dim()));
    older_ = parts_.TextButton(Loc("EditorAgent.Chats.ShowMore", "Show more"), false,
                               Delegate<void()>::CreateLambda([this]() noexcept {
                                   limit_ += RowStep;
                                   actions_.RefreshChats();
                               }));
    auto chats = parts_.Column(ContentGap);
    parts_.Add(chats, list_);
    parts_.Add(chats, nothing_);
    parts_.Add(chats, older_, {.alignment = ui::StackAlignment::Center});
    scroll_ = parts_.Make<ui::ScrollView>();
    // 목록은 옆줄의 전체 폭을 쓰고 줄이 스스로 여백을 둔다.
    const ui::StackSlot first{.crossBefore = Margin, .crossAfter = Margin};
    const ui::StackSlot next{.before = ToolGap, .crossBefore = Margin, .crossAfter = Margin};
    parts_.Add(column, agent_, first);
    parts_.Add(column, new_, next);
    ui::StackSlot searchButton = next;
    searchButton.after = SearchRest;
    ui::StackSlot searchBar = next;
    searchBar.before += SearchDrop;
    parts_.Add(column, searchButton_, searchButton);
    parts_.Add(column, searchBar_, searchBar);
    parts_.Add(column, scroll_, ui::Fill(1));
    if (!parts_.IsGood()) {
        return parts_.Take();
    }

    agent_->SetContentAlignment(ui::StackAlignment::Fill, ui::StackAlignment::Center);
    parts_.Check(agent_->SetContentPadding(ToolPadding));
    parts_.Check(scroll_->TryAddChild(chats));
    scroll_->SetClipToBounds(true);
    parts_.Check(SetStyleBrush(ui::StyleBrush::Color(ui::ThemeSlot::Panel)));
    parts_.Check(SetPadding({0, Margin, 0, 0}));
    parts_.Check(TryAddChild(column));
    return parts_.Take();
}

Result<void> AssistantSidebar::FillAgents(ui::MenuBuilder& menu) noexcept {
    menu.BeginSection(Loc("EditorAgent.Agents.Heading", "AGENT"));
    const Span<const AgentChatAgent> agents = agents_.Agents();
    for (usize index = 0; index < agents.Size(); ++index) {
        // 설치되지 않은 것도 고를 수 있다. 고르면 창이 설치하는 법을 알려 준다.
        String program(parts_.GetAllocator());
        const bool installed = actions_.FindProgram(index, program);
        menu.AddEntry(
            Text::FromValue(agents[index].name.View()),
            {.execute = Delegate<void()>::CreateLambda(
                 [this, index]() noexcept { actions_.ChooseAgent(index); }),
             .isChecked = Delegate<bool()>::CreateLambda(
                 [this, index]() noexcept { return agents_.ChosenIndex() == index; }),
             .check = ui::MenuCheckKind::Check,
             .icon = assistant_icons::Agent,
             .toolTip = installed ? Text::FromValue(program.View())
                                  : Text(Loc("EditorAgent.Agents.MissingTip",
                                             "Not installed. Choose it to see how to install it")),
             .isDimmed = !installed});
    }

    menu.AddSeparator();
    menu.AddEntry(Loc("EditorAgent.Agents.Settings", "Agent Settings…"),
                  {.execute = Delegate<void()>::CreateLambda(
                       [this]() noexcept { actions_.OpenAgentSettings(); }),
                   .icon = ui::icons::Settings});
    return Result<void>::Success();
}

Result<void> AssistantSidebar::Collect(DateTime now, Array<Line>& out,
                                       usize& hidden) const noexcept {
    hidden = 0;
    const bool searching = !library_.Search().IsEmpty();
    for (const UniquePtr<AgentChatSession>& chat : library_.Chats()) {
        // 아직 말하지 않은 대화는 목록에 없다. + 단추가 그것이다.
        const bool spoken =
            chat->IsSaved() || (chat->Chat() != nullptr && !chat->Chat()->Turns().IsEmpty());
        const bool wanted =
            searching ? library_.Matches(*chat) : chat->Record().agent.View() == library_.Agent();
        if (!spoken || !wanted) {
            continue;
        }

        if (out.Size() == limit_) {
            ++hidden;
            continue;
        }

        if (auto added = out.TryPushBack(
                {.group = AssistantChatGroupOf(chat->Record(), now), .chat = chat.Get()});
            !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

bool AssistantSidebar::IsSameList(const Array<Line>& lines) const noexcept {
    if (lines.Size() != rows_.Size()) {
        return false;
    }

    for (usize index = 0; index < lines.Size(); ++index) {
        if (lines[index].group != groups_[index] ||
            lines[index].chat->Record().id.View() != rows_[index]->Id()) {
            return false;
        }
    }

    return true;
}

void AssistantSidebar::Rebuild(const Array<Line>& lines) noexcept {
    // 순서가 바뀌어도 있던 줄은 다시 쓴다. 이름을 고치는 중이거나 메뉴를 연 줄이 사라지지 않는다.
    Array<SharedPtr<AssistantChatRow>> old = Move(rows_);
    rows_ = Array<SharedPtr<AssistantChatRow>>(parts_.GetAllocator());
    groups_.Clear();
    while (list_->ChildCount() > 0) {
        list_->RemoveSlot(*list_->ChildAt(list_->ChildCount() - 1));
    }

    for (usize index = 0; index < lines.Size(); ++index) {
        const AssistantChatGroup group = lines[index].group;
        if (index == 0 || lines[index - 1].group != group) {
            auto name = parts_.Label(AssistantChatGroupName(group), AssistantStyle::Caption(),
                                     AssistantStyle::Dim());
            if (name) {
                name->SetOverflow(ui::TextOverflow::Fade);
            }

            parts_.Add(list_, parts_.Pad(HeadingPadding, name));
        }

        const StringView id = lines[index].chat->Record().id.View();
        SharedPtr<AssistantChatRow> row;
        for (SharedPtr<AssistantChatRow>& kept : old) {
            if (kept && kept->Id() == id) {
                row = Move(kept);
                break;
            }
        }

        if (!row) {
            row = parts_.Make<AssistantChatRow>(parts_, actions_);
            if (!row || !parts_.Check(row->Build(id))) {
                return;
            }
        }

        parts_.Add(list_, row);
        parts_.Check(rows_.TryPushBack(Move(row)));
        parts_.Check(groups_.TryPushBack(group));
    }
}

void AssistantSidebar::SetNarrow(bool narrow) noexcept {
    narrow_ = narrow;
    arranged_ = true;
    const ui::Visibility wideOnly = narrow ? ui::Visibility::Collapsed : ui::Visibility::Visible;
    agentName_->SetVisibility(narrow ? ui::Visibility::Collapsed
                                     : ui::Visibility::HitTestInvisible);
    newName_->SetVisibility(agentName_->GetVisibility());
    searchName_->SetVisibility(agentName_->GetVisibility());
    searchBar_->SetVisibility(wideOnly);
    // 접힌 줄에는 막대를 둘 폭이 없다. 막대가 이름과 ⋮의 자리를 차지한다. 휠은 그대로 듣는다.
    scroll_->SetShowScrollbar(!narrow);
    searchButton_->SetVisibility(narrow ? ui::Visibility::Visible : ui::Visibility::Collapsed);
    new_->SetContentAlignment(narrow ? ui::StackAlignment::Center : ui::StackAlignment::Fill,
                              ui::StackAlignment::Center);
    searchButton_->SetContentAlignment(ui::StackAlignment::Center, ui::StackAlignment::Center);
}

Result<void> AssistantSidebar::Refresh(bool narrow, DateTime now) noexcept {
    if (!arranged_ || narrow != narrow_) {
        // 접으면 찾던 것도 끝난다. 접힌 채로는 무엇으로 추린 목록인지 보이지 않는다.
        if (narrow && !library_.Search().IsEmpty()) {
            search_->Clear(0);
            library_.SetSearch({});
        }

        SetNarrow(narrow);
    }

    if (agentsRevision_ != agents_.Revision()) {
        agentsRevision_ = agents_.Revision();
        const Text name = Text::FromValue(agents_.Chosen().name.View());
        parts_.SetText(agentName_, name, AssistantStyle::Strong());
        parts_.Name(agent_, name);
    }

    // 이름이 다 보이면 같은 말을 툴팁으로 되풀이하지 않는다.
    if (agentTip_ != agentsRevision_ || agentTipNarrow_ != narrow_) {
        agentTip_ = agentsRevision_;
        agentTipNarrow_ = narrow_;
        parts_.ToolTip(agent_, narrow_ ? Text::FromValue(agents_.Chosen().name.View()) : Text());
    }

    Array<Line> lines(parts_.GetAllocator());
    usize hidden = 0;
    if (auto collected = Collect(now, lines, hidden); !collected) {
        return collected;
    }

    if (!IsSameList(lines)) {
        Rebuild(lines);
    }

    const bool searching = !library_.Search().IsEmpty();
    for (usize index = 0; index < rows_.Size() && parts_.IsGood(); ++index) {
        const AgentChatSession& chat = *lines[index].chat;
        parts_.Check(rows_[index]->Refresh(
            chat, {.selected = library_.Current() == &chat,
                   .narrow = narrow,
                   .tellsAgent = searching && chat.Record().agent.View() != library_.Agent()}));
    }

    older_->SetVisibility(hidden > 0 && !narrow ? ui::Visibility::Visible
                                                : ui::Visibility::Collapsed);
    nothing_->SetVisibility(searching && lines.IsEmpty() ? ui::Visibility::HitTestInvisible
                                                         : ui::Visibility::Collapsed);
    if (searches_ && !narrow) {
        searches_ = false;
        if (ui::Application* const application = ui::Application::Find(*this)) {
            // 초점을 주지 못해도 칸은 보이므로 누르면 된다.
            static_cast<void>(
                application->SetFocus(application->LastInputUser(), search_->Box()->Editor()));
        }
    }

    return parts_.Take();
}

} // namespace rocks::editor
