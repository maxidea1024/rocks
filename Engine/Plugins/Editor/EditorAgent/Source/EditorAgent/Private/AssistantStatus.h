#pragma once

#include <Core/Containers/Array.h>
#include <Core/Delegate.h>
#include <Core/Lifetime/ModuleLease.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <EditorFramework/Menus/MenuOwnerToken.h>
#include <Localization/Text.h>
#include <ToolElements/ToolBars/ToolBarOverlay.h>

namespace rocks::editor {

class AgentChatLibrary;
class AgentChatSession;
class EditorNotifications;
class MenuRegistry;

// 상태 막대의 Assistant 단추와 알림이다(Docs/Design/EditorAgent 1.7절). 창을 보고 있지 않아도
// 에이전트가 일하는지, 허락을 기다리는지, 답을 마쳤는지를 알린다.
//
// 게임 스레드 전용이다. Args의 것들은 이 객체보다 오래 산다.
class AssistantStatus final {
public:
    // 셋이 함께면 앞의 것을 보인다.
    enum class State : uint8 {
        Asks,
        Works,
        Unseen,
        Idle
    };

    struct Args {
        AgentChatLibrary& library;
        MenuRegistry& menus;
        EditorNotifications& notifications;
        // 창을 열고 닫는다.
        Delegate<void()> toggle;
        // 창을 앞으로 낸다.
        Delegate<void()> open;
        // 창이 보이는지다.
        Delegate<bool()> isShown;
    };

    AssistantStatus(Allocator& allocator, Args&& args) noexcept;
    ~AssistantStatus() noexcept = default;
    AssistantStatus(const AssistantStatus&) = delete;
    AssistantStatus& operator=(const AssistantStatus&) = delete;

    // 단추를 단다. 한 번만 부른다.
    Result<void> Initialize(ModuleLease lease) noexcept;
    // 대화들의 상태를 읽어 단추의 배지를 고치고, 창을 보고 있지 않으면 알린다. 프레임마다 부른다.
    void Update() noexcept;

    State Shown() const noexcept {
        return state_;
    }

private:
    // 대화 하나를 마지막으로 본 상태다. Idle인 대화는 두지 않는다.
    struct Told {
        String chat;
        State state = State::Idle;
    };

    static State StateOf(const AgentChatSession& chat) noexcept;
    // 상태가 바뀐 대화면 참이고 새 상태를 기억한다.
    bool Remember(StringView chat, State state) noexcept;
    Result<void> AddEntry() noexcept;
    static Text Describe(State state) noexcept;
    static ui::ToolBarOverlay BadgeOf(State state) noexcept;
    void Notify(const AgentChatSession& chat, State state) noexcept;
    void OpenChat(StringView id) noexcept;

    Allocator& allocator_;
    Args args_;
    MenuOwnerToken owner_;
    Array<Told> told_;
    // 알림은 이 객체보다 오래 남을 수 있다.
    SharedPtr<bool> alive_;
    State state_ = State::Idle;
};

} // namespace rocks::editor
