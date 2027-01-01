#pragma once

#include "AgentChatDisk.h"
#include "AgentChatLibrary.h"
#include "AgentChatPreferences.h"
#include "AgentChatSelection.h"
#include "AgentChatStore.h"
#include "AgentChatToolHost.h"
#include "AgentObjectIdStore.h"
#include "AgentProtocol.h"
#include "AgentScenePainter.h"
#include "AgentServer.h"
#include "AgentTools.h"

#include <Core/Containers/Span.h>
#include <Core/Diagnostics/RingLogSink.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Text/String.h>
#include <Object/AssetId.h>

namespace rocks {
class HostServices;
} // namespace rocks

namespace rocks::ui {
class Element;
} // namespace rocks::ui

namespace rocks::editor {

struct AgentChatScript;
class AssistantPanel;
struct ElementHelpSubject;
struct PanelContext;
class ShellExtensions;

// 셸과 에이전트를 잇는다: 프레임마다 온 메시지를 꺼내 도구를 부르고 답을 보낸다. Assistant 창의
// 대화들도 들고 있다. 메시지가 오면 받는 스레드가 셸 루프를 깨우므로 에디터가 쉬고 있어도 바로
// 답한다.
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
    // Assistant 창의 내용을 만든다. 닫았다 다시 열어도 대화가 이어진다.
    Result<SharedPtr<ui::Element>> MakePanel(const PanelContext& context) noexcept;

    // Assistant 창이 어느 창에 보이는지다. 다른 탭 뒤에 있으면 거짓이다.
    bool IsPanelShown() const noexcept;
    // 사용자가 무엇인지 물은 화면 요소를 대화로 묻는다. 창을 연 뒤에 부른다.
    void AskAbout(const ElementHelpSubject& subject) noexcept;

    // 다른 창의 Ask Assistant다. 창을 연 뒤에 부른다.
    void AskAboutSelection() noexcept;
    void AskAboutAssets(Span<const AssetId> assets) noexcept;
    void AskAboutLog(StringView lines) noexcept;

    AgentChatLibrary& Library() noexcept {
        return library_;
    }

    AgentChatPreferences& Preferences() noexcept {
        return preferences_;
    }

    // self-test: 프로그램 대신 script대로 답하는 빈 목록을 연다. 그동안의 대화는 디스크에 적지
    // 않는다. nullptr이면 그 대화를 버리고 다음 Update에서 프로젝트의 대화로 돌아간다. script는
    // 그때까지 산다.
    void Rehearse(const AgentChatScript* script) noexcept;

    // 셸에서 떨어진다. 에이전트 프로그램과 연결을 끝내고 에디터 세션에서 손을 뗀다. 다시 붙으면
    // Update가 이어진다.
    void Detach() noexcept;

    // 고른 에이전트를 이 프로젝트에서 실행해도 된다고 적는다. 앞서 NotAllowed였던 말을 다시 보내는
    // 것은 부른 쪽의 일이다.
    void AllowProgram() noexcept;
    // agent의 프로그램이 이 PC의 어디에 있는지다. 없으면 거짓이다. 디스크를 보므로 메뉴를 열 때만
    // 부른다.
    bool FindProgram(const AgentChatAgent& agent, String& program) const noexcept;

private:
    void Start() noexcept;
    bool IsTurnedOffByProject() const noexcept;
    void AnswerAgents() noexcept;
    void SendFinished() noexcept;
    void SendAnswer(uint64 connection, StringView answer) noexcept;
    // 연 프로젝트의 대화를 읽는다. 앞과 같은 프로젝트면 아무 일도 없다.
    void FollowProject() noexcept;
    // 에이전트가 돌 폴더다. 프로젝트를 열지 않았으면 엔진 폴더다.
    Result<void> ProjectDirectory(String& out) const noexcept;
    Result<UniquePtr<AgentChatLink>> MakeLink() noexcept;
    AgentChatProblem PrepareChat(const AgentChatRecord& record, AgentChatCommand& command) noexcept;
    AgentChatProblem BuildCommand(const AgentChatRecord& record,
                                  AgentChatCommand& command) noexcept;

    Allocator& allocator_;
    ShellExtensions& extensions_;
    const HostServices& services_;
    SharedPtr<RingLogSink> log_;
    AgentChatPreferences preferences_;
    AgentChatSelection agents_;
    AgentChatDisk disk_;
    AgentChatStore store_;
    AgentChatLibrary library_;
    AgentScenePainter painter_;
    AgentTools tools_;
    AgentObjectIdStore objects_;
    AgentChatToolHost host_;
    AgentProtocol protocol_;
    AgentServer server_;
    WeakPtr<AssistantPanel> panel_; // 열린 창이다
    // 대화를 읽은 프로젝트다.
    String project_;
    uint64 agentsRevision_ = 0;
    bool started_ = false; // 한 셸에서 한 번만 열어 본다(실패를 프레임마다 되풀이하지 않는다)
    // 대본대로 답하는 동안만 있다.
    const AgentChatScript* script_ = nullptr;
    bool diskNoted_ = false;
    // 저장하지 못한 것을 창이 열리면 알린다.
    bool tellsUnsaved_ = false;
};

} // namespace rocks::editor
