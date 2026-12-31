#include "AssistantStatus.h"

#include "AgentChatLibrary.h"
#include "AssistantPanelId.h"
#include "AssistantStyle.h"
#include "AssistantText.h"
#include "EditorAgentLog.h"

#include <Base/InitializerList.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Move.h>
#include <EditorFramework/Menus/MenuRegistry.h>
#include <EditorFramework/Notifications/EditorNotifications.h>
#include <EditorFramework/Shell/ShellMenuNames.h>
#include <Localization/Loc.h>
#include <UiFramework/Notifications/NotificationInfo.h>

namespace rocks::editor {

namespace {

constexpr StringView StatusSection = "Assistant";
// 읽고 누를 시간을 준다.
constexpr float NoticeSeconds = 8;

} // namespace

AssistantStatus::AssistantStatus(Allocator& allocator, Args&& args) noexcept
    : allocator_(allocator), args_(Move(args)), told_(allocator) {
}

Result<void> AssistantStatus::Initialize(ModuleLease lease) noexcept {
    auto alive = SharedPtr<bool>::TryMake(allocator_, true);
    if (!alive) {
        return Result<void>::Failure(alive.Error());
    }

    alive_ = Move(alive.Value());
    auto owner = args_.menus.CreateOwner("EditorAgent.Status", Move(lease));
    if (!owner) {
        return Result<void>::Failure(owner.Error());
    }

    owner_ = Move(owner.Value());
    // UE처럼 막대의 오른쪽 끝에 둔다.
    auto added = args_.menus.AddSection(
        owner_, ShellStatusBarToolBarName,
        {.name = StatusSection, .insert = {.position = MenuInsertPosition::Last}});
    if (added) {
        added = AddEntry();
    }

    if (!added) {
        owner_.Reset();
    }

    return added;
}

Result<void> AssistantStatus::AddEntry() noexcept {
    ui::MenuAction action{
        .execute = Delegate<void()>::CreateLambda([this]() noexcept { args_.toggle.Execute(); }),
        .isChecked =
            Delegate<bool()>::CreateLambda([this]() noexcept { return args_.isShown.Execute(); }),
        .check = ui::MenuCheckKind::Check,
        .icon = assistant_icons::Assistant,
        .toolTip = Loc("EditorAgent.Status.ToolTip", "Open or close the Assistant"),
        .describe = Delegate<Text()>::CreateLambda([this]() noexcept { return Describe(state_); })};
    if (state_ != State::Idle) {
        action.overlayIcon =
            state_ == State::Works ? assistant_icons::BadgeWorking : assistant_icons::Badge;
        action.overlayColor = state_ == State::Asks ? AssistantStyle::Slot(ui::ThemeSlot::Warning)
                              : state_ == State::Works
                                  ? ui::ColorRef{ui::ColorSource::Foreground}
                                  : AssistantStyle::Slot(ui::ThemeSlot::Primary);
    }

    return args_.menus.AddEntry(owner_, ShellStatusBarToolBarName, StatusSection,
                                {.kind = MenuEntryKind::Action,
                                 .name = AssistantPanelId,
                                 .label = AssistantPanelName,
                                 .action = Move(action),
                                 .showLabel = true});
}

Text AssistantStatus::Describe(State state) noexcept {
    switch (state) {
    case State::Asks:
        return Loc("EditorAgent.Status.Asks", "The Assistant is waiting for your answer");
    case State::Works:
        return Loc("EditorAgent.Status.Works", "The Assistant is working");
    case State::Unseen:
        return Loc("EditorAgent.Status.Unseen", "The Assistant has a new answer");
    case State::Idle:
        break;
    }

    return {};
}

AssistantStatus::State AssistantStatus::StateOf(const AgentChatSession& chat) noexcept {
    const AgentChat* const talk = chat.Chat();
    return talk == nullptr               ? State::Idle
           : !talk->Requests().IsEmpty() ? State::Asks
           : talk->IsWorking()           ? State::Works
           : talk->IsUnseen()            ? State::Unseen
                                         : State::Idle;
}

bool AssistantStatus::Remember(StringView chat, State state) noexcept {
    for (usize index = 0; index < told_.Size(); ++index) {
        if (told_[index].chat.View() != chat) {
            continue;
        }

        const bool changed = told_[index].state != state;
        told_[index].state = state;
        if (state == State::Idle) {
            static_cast<void>(told_.TryRemoveAt(index));
        }

        return changed;
    }

    if (state == State::Idle) {
        return false;
    }

    // 기억하지 못하면 알리지 않는다. 프레임마다 같은 알림이 뜨는 것보다 낫다.
    Told told{.chat = String(allocator_), .state = state};
    return told.chat.TryAssign(chat) && told_.TryPushBack(Move(told));
}

void AssistantStatus::Update() noexcept {
    if (!owner_.IsActive()) {
        return;
    }

    State state = State::Idle;
    const bool shown = args_.isShown.Execute();
    for (const UniquePtr<AgentChatSession>& chat : args_.library.Chats()) {
        const State here = StateOf(*chat);
        state = here < state ? here : state;
        if (Remember(chat->Record().id.View(), here) && !shown &&
            (here == State::Asks || here == State::Unseen)) {
            Notify(*chat, here);
        }
    }

    if (state == state_) {
        return;
    }

    state_ = state;
    // 실패하면 앞의 단추가 남는다. 툴팁은 그래도 지금 상태를 말한다.
    if (auto added = AddEntry(); !added) {
        Log::Warning(LogEditorAgent, "The Assistant button could not be updated ({Error})",
                     ErrorCodeName(added.Error()));
    }
}

void AssistantStatus::Notify(const AgentChatSession& chat, State state) noexcept {
    auto id = SharedPtr<String>::TryMake(allocator_, allocator_);
    if (!id || !id.Value()->TryAssign(chat.Record().id.View())) {
        return;
    }

    ui::NotificationInfo info(allocator_);
    info.text = Describe(state);
    info.subText = AssistantText::ChatTitle(chat);
    info.image = assistant_icons::Assistant;
    info.useThrobber = false;
    info.useSuccessFailIcons = false;
    info.expireDuration = NoticeSeconds;
    info.hyperlinkText = Loc("EditorAgent.Status.Open", "Open Assistant");
    info.onHyperlink = Delegate<void()>::CreateLambda(
        [this, alive = WeakPtr<bool>(alive_), id = Move(id.Value())]() noexcept {
            if (alive.Lock()) {
                OpenChat(id->View());
            }
        });
    // 버린 알림은 서비스가 로그에 남긴다.
    static_cast<void>(args_.notifications.Add(Move(info)));
}

void AssistantStatus::OpenChat(StringView id) noexcept {
    for (const UniquePtr<AgentChatSession>& session : args_.library.Chats()) {
        if (session->Record().id.View() == id) {
            args_.library.Select(*session);
            break;
        }
    }

    args_.open.Execute();
}

} // namespace rocks::editor
