#pragma once

#include "AgentChatLink.h"

#include <Platform/Process.h>
#include <Platform/Sync.h>
#include <Platform/Thread.h>

namespace rocks::editor {

// 에이전트 프로그램을 자식 프로세스로 띄우는 길이다. 프로세스를 만지는 일은 모두 전용 스레드가
// 하므로 게임 스레드는 큐만 만진다.
//
// 사용 예:
//   AgentChatProcess process(allocator, &platform::WakeMessageWait);
//   if (auto started = process.Start(command); !started) { ... }
//   (void)process.Send("{}\n");
//   process.Take(events);   // 프레임마다
//
// 스레드: 공개 함수는 소유 스레드(게임 스레드)에서만 부른다. queued는 전용 스레드에서 불린다.
class AgentChatProcess final : public AgentChatLink {
public:
    // 한 줄의 상한이다. 넘으면 프로그램을 끝낸다.
    static constexpr usize MaxLineBytes = usize(16) << 20;

    // queued는 새 사건이 큐에 들어갈 때마다 부른다(잠든 셸 루프를 깨운다). 비우면 부르지 않는다.
    AgentChatProcess(Allocator& allocator, void (*queued)() noexcept) noexcept;
    ~AgentChatProcess() noexcept override;
    AgentChatProcess(const AgentChatProcess&) = delete;
    AgentChatProcess& operator=(const AgentChatProcess&) = delete;

    Result<void> Start(const AgentChatCommand& command) noexcept override;
    Result<void> Send(StringView lines) noexcept override;
    void Stop() noexcept override;
    bool IsRunning() const noexcept override;
    bool HasEvents() const noexcept override;
    void Take(Array<AgentChatLinkEvent>& events) noexcept override;

private:
    static void WorkThread(void* process) noexcept;
    void Work() noexcept;
    // 프로그램이 출력을 닫거나 멈추라고 할 때까지 나른다. 거짓이면 이 쪽에서 그만둔 것이다.
    bool Carry(platform::Process& process, String& errors) noexcept;
    bool WriteSome(platform::Process& process, String& sending, usize& sent) noexcept;
    // 읽은 조각을 줄로 나눠 넣는다.
    bool QueueLines(StringView bytes, String& pending) noexcept;
    bool Queue(AgentChatLinkEventKind kind, StringView text) noexcept;
    bool IsStopping() const noexcept;

    Allocator& allocator_;
    void (*queued_)() noexcept;
    platform::Thread thread_;
    // 전용 스레드가 도는 동안 바뀌지 않는다.
    AgentChatCommand command_;

    mutable platform::Mutex mutex_;
    bool running_ = false;
    bool stopping_ = false;
    String outgoing_;
    Array<AgentChatLinkEvent> incoming_;
};

} // namespace rocks::editor
