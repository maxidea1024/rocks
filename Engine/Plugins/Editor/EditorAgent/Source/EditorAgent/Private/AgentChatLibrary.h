#pragma once

#include "AgentChatEditorLink.h"
#include "AgentChatArchive.h"
#include "AgentChatConnections.h"
#include "AgentChatSelection.h"
#include "AgentChatSession.h"
#include "AgentChatStore.h"

#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>

namespace rocks::editor {

// 프로젝트의 대화 전부다. 다른 대화를 보는 동안에도 일하던 대화는 이어진다.
//
// 한꺼번에 일하는 대화는 MaxWorking까지다. 넘으면 새 말은 기다렸다가 자리가 나면 간다. 쉬는
// 프로그램은 오래 쓰지 않았거나 자리가 모자랄 때 끝내는데, 다음 말에 이어 갈 수 있는 것만 끝낸다.
//
// 게임 스레드 전용이다. AgentChatSession의 포인터는 Delete하거나 Load할 때까지 유효하다.
//
// 사용 예:
//   AgentChatLibrary library(allocator, store, Move(hooks));
//   library.Load();
//   library.SetAgent(agents.Chosen());
//   library.Send("Add a lamp", {});
//   library.Update();   // 프레임마다
class AgentChatLibrary final : public AgentChatConnections {
public:
    // 물음에 답하면 다시 일하므로 잠시 이보다 많을 수 있다.
    static constexpr usize MaxWorking = 3;
    // 켜 두는 프로그램의 수다. 도구 연결의 자리(AgentServer::MaxConnections)에서 밖의 몫을 뺀
    // 것이다.
    static constexpr usize MaxRunning = 6;
    static constexpr uint64 IdleProgramMilliseconds = 10 * 60 * 1000;
    // 답을 마친 에이전트가 레벨 도구에 이어지기를 기다리는 때다. 짧게 답하는 에이전트는 도구를
    // 준비하기 전에 답을 마칠 수 있다.
    static constexpr uint64 ConnectWaitMilliseconds = 5000;
    // 사용자가 다시 잇게 한 프로그램을 기다리는 때다. 프로그램이 새로 뜨는 시간이 든다.
    static constexpr uint64 ReconnectWaitMilliseconds = 15000;

    AgentChatLibrary(Allocator& allocator, AgentChatStore& store,
                     AgentChatSessionHooks&& hooks) noexcept;
    AgentChatLibrary(const AgentChatLibrary&) = delete;
    AgentChatLibrary& operator=(const AgentChatLibrary&) = delete;

    // store에서 목록을 읽는다. 앞의 대화는 프로그램까지 모두 끝낸다.
    void Load() noexcept;
    // 고를 수 있는 에이전트다. 저장된 대화의 에이전트가 여기에 없거나 명령이 다르면 읽기만 한다.
    void SetAgents(Span<const AgentChatAgent> agents) noexcept;
    // 새 대화가 말할 에이전트다. 바뀌었거나 보는 대화가 없으면(Load 뒤) 그 에이전트의 새 대화를
    // 연다.
    void SetAgent(const AgentChatAgent& agent) noexcept;
    // 새 대화의 모드다(AgentChatMode). 에디터의 모드를 쓰는 에이전트에만 듣는다.
    void SetDefaultMode(StringView mode) noexcept;

    StringView Agent() const noexcept {
        return agent_.name.View();
    }

    // 사용자가 Current를 보고 있는지다. 보고 있지 않으면 새 답이 AgentChat::IsUnseen으로 남는다.
    void SetWatched(bool watched) noexcept;

    // 최근에 쓴 것부터다. 고정한 것이 앞에 온다. 다른 에이전트의 것도 들어 있다.
    Span<const UniquePtr<AgentChatSession>> Chats() const noexcept {
        return chats_.View();
    }

    AgentChatSession* Current() noexcept {
        return current_;
    }

    // 새 대화를 연다. 아직 말하지 않은 대화가 있으면 그것을 연다.
    void New() noexcept;
    void Select(AgentChatSession& chat) noexcept;
    // 디스크에서도 지운다. 보던 대화면 새 대화를 연다. 다른 에디터가 쓰고 있으면 거짓이다.
    bool Delete(AgentChatSession& chat) noexcept;
    // 아래 둘도 다른 에디터가 쓰고 있으면 거짓이다.
    bool SetPinned(AgentChatSession& chat, bool pinned) noexcept;
    bool Rename(AgentChatSession& chat, StringView title) noexcept;
    // 다른 에디터가 쓰던 대화를 다시 맡아 본다. 아직 쓰고 있으면 거짓이고 그대로다.
    bool TakeOver(AgentChatSession& chat) noexcept;
    // 읽기만 하던 대화를 지금 에이전트가 잇게 한다.
    void Adopt(AgentChatSession& chat) noexcept;

    // 보는 대화에 말한다. 자리가 없으면 기다린다. 거짓이면 아무것도 바뀌지 않았고 까닭은 그 대화의
    // Problem이다.
    bool Send(StringView text, Array<AgentChatAttachment>&& attachments) noexcept;
    // 멈춘 뒤 남은 말을 다시 보낸다.
    void Continue(AgentChatSession& chat) noexcept;
    // 말하기 전에 프로그램을 띄워 고를 것의 목록을 받는다. Claude Code만 한다. 자리가 없으면 하지
    // 않는다.
    void WarmUp() noexcept;
    // 사용자가 다시 해 보라고 했을 때 어느 에이전트든 띄운다. 못 띄운 까닭은 그 대화의 Problem이다.
    void StartProgram() noexcept;
    // 보는 대화의 프로그램을 끝내고 새로 띄워 레벨 도구에 다시 잇게 한다.
    void Reconnect() noexcept;
    AgentChatEditorLink EditorLink(const AgentChatSession& chat) const noexcept;
    // 모든 프로그램을 끝낸다. 대화는 남는다.
    void EndAll() noexcept;
    // 일하는 모든 대화를 멈춘다. 그 순간부터 레벨을 고치지 못한다. 기다리는 말은 남는다.
    void StopAll() noexcept;
    void Update() noexcept;
    // Update가 할 일이 있는지다.
    bool NeedsUpdate() const noexcept;
    // 차례가 끝나지 않은 대화의 수다. 사용자의 답을 기다리는 것도 센다.
    usize WorkingCount() const noexcept;
    // MaxWorking의 자리를 쓰는 대화의 수다. 답을 기다리는 대화는 모델을 쓰지 않으므로 세지 않는다.
    usize BusyCount() const noexcept;

    // 대화의 제목과 내용에서 찾는다. 읽지 않은 대화는 Update마다 조금씩 읽는다. 비면 모두 보인다.
    void SetSearch(StringView text) noexcept;

    StringView Search() const noexcept {
        return search_.View();
    }

    bool Matches(const AgentChatSession& chat) const noexcept;

    // 목록이나 고른 것이 바뀔 때마다 커진다. 대화의 내용은 AgentChat::Revision이다.
    uint64 Revision() const noexcept {
        return revision_;
    }

    bool Connect(uint64 connection, StringView token) noexcept override;
    void Disconnect(uint64 connection) noexcept override;
    AgentChat* ChatOf(uint64 connection) noexcept override;
    AgentChat* PlanningChat() noexcept override;

private:
    AgentChatSession* Add(AgentChatRecord&& record, bool isSaved) noexcept;
    AgentChatSession* Create() noexcept;
    void Open(AgentChatSession& chat) noexcept;
    void CheckAgent(AgentChatSession& chat) noexcept;
    void ShowKnownOptions(AgentChatSession& chat, bool usePicks) noexcept;
    void Remember(const AgentChatSession& chat) noexcept;
    AgentChatKnownOptions* KnownOptions(StringView agent, bool make) noexcept;
    void UpdateChat(AgentChatSession& chat, uint64 now) noexcept;
    // 답은 마쳤는데 레벨 도구에 이어지지 않은 것을 알릴 때가 되었는지다.
    bool ShouldTellNoEditor(const AgentChatSession& chat, uint64 now) const noexcept;
    // 프로그램 하나를 더 띄울 자리를 만든다. 만들 수 없으면 거짓이다.
    bool MakeRoom(const AgentChatSession& chat) noexcept;
    void ReadOneForSearch() noexcept;
    void Sort() noexcept;

    Allocator& allocator_;
    AgentChatStore& store_;
    AgentChatSessionHooks hooks_;
    Array<UniquePtr<AgentChatSession>> chats_;
    Array<AgentChatAgent> agents_;
    Array<AgentChatKnownOptions> known_;
    AgentChatAgent agent_;
    String mode_;
    String search_;
    AgentChatSession* current_ = nullptr;
    uint64 revision_ = 1;
    bool isWatched_ = false;
};

} // namespace rocks::editor
