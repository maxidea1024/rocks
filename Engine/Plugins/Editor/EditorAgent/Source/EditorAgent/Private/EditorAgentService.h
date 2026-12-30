#pragma once

#include "AgentChat.h"
#include "AgentChatPanel.h"
#include "AgentChatProcess.h"
#include "AgentChatSelection.h"
#include "AgentProtocol.h"
#include "AgentServer.h"
#include "AgentTools.h"

#include <Core/Diagnostics/RingLogSink.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>

namespace rocks {
class HostServices;
} // namespace rocks

namespace rocks::editor {

struct PanelContext;
class ShellExtensions;

// 셸과 에이전트를 잇는다: 프레임마다 온 메시지를 꺼내 도구를 부르고 답을 보낸다. 대화 창의 대화도
// 들고 있다. 메시지가 오면 받는 스레드가 셸 루프를 깨우므로 에디터가 쉬고 있어도 바로 답한다.
//
// 게임 스레드 전용이다.
class EditorAgentService final {
public:
    // services에서 프로젝트가 켠 플러그인 목록(ProjectPluginSet)을 찾는다.
    EditorAgentService(Allocator& allocator, ShellExtensions& extensions,
                       const HostServices& services) noexcept;
    ~EditorAgentService() noexcept;
    EditorAgentService(const EditorAgentService&) = delete;
    EditorAgentService& operator=(const EditorAgentService&) = delete;

    // 셸 프레임마다 부른다. 처음 부를 때 연결을 받기 시작한다.
    void Update() noexcept;
    // 처리하지 않은 메시지나 화면에 옮길 것이 남았는지다.
    bool NeedsFrames() const noexcept;
    // 대화 패널을 만든다. 닫았다 다시 열어도 대화가 이어진다.
    Result<SharedPtr<ui::Element>> MakePanel(const PanelContext& context) noexcept;

    // 셸에서 떨어진다. 에이전트 프로그램과 연결을 끝내고 에디터 세션에서 손을 뗀다. 다시 붙으면
    // Update가 이어진다.
    void Detach() noexcept;

private:
    void Start() noexcept;
    bool IsTurnedOffByProject() const noexcept;
    void AnswerAgents() noexcept;
    AgentChatProblem PrepareChat(StringView session, AgentChatCommand& command) noexcept;

    Allocator& allocator_;
    ShellExtensions& extensions_;
    const HostServices& services_;
    SharedPtr<RingLogSink> log_;
    AgentTools tools_;
    AgentProtocol protocol_;
    AgentServer server_;
    AgentChatSelection agents_;
    AgentChatProcess chatProgram_;
    AgentChat chat_;
    WeakPtr<AgentChatPanel> panel_; // 열린 패널이다
    bool started_ = false; // 한 셸에서 한 번만 열어 본다(실패를 프레임마다 되풀이하지 않는다)
};

} // namespace rocks::editor
