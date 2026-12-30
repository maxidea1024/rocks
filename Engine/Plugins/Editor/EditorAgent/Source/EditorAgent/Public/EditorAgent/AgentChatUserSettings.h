#pragma once

#include <Core/Containers/Array.h>
#include <Core/Text/String.h>
#include <Meta/Annotations.h>

namespace rocks::editor {

// 사용자가 더한 에이전트 하나다.
ROCKS_STRUCT()
struct AgentChatCustomAgent {
    ROCKS_GENERATED_BODY()

    explicit AgentChatCustomAgent(Allocator& allocator) noexcept
        : name(allocator), command(allocator) {
    }

    // 고르는 목록에 보일 이름이다. 처음부터 있는 에이전트와 같으면 그것을 대신한다.
    ROCKS_PROPERTY(Edit, Category = "Agent", DisplayName = "Name",
                   Help = "The name in the agent list. Use the name of a built-in agent to replace "
                          "its command.")
    String name;

    // 띄우는 명령줄이다. 셸 문법은 쓰지 않는다.
    ROCKS_PROPERTY(Edit, Category = "Agent", DisplayName = "Command",
                   Help = "The command that starts the agent in Agent Client Protocol mode, for "
                          "example: opencode acp. Put a path with spaces in double quotes.")
    String command;
};

// 대화 창의 사용자 설정이다(Docs/Design/EditorAgent). Editor Preferences의 AI Agent 절에 서고
// 바꾼 값은 사용자 층에 저장된다. EditorAgent 모듈이 등록하고 AgentChatSelection이 읽는다.
//
// 프로젝트가 정한 customAgents는 쓰지 않는다. 연 프로젝트가 사용자의 컴퓨터에서 실행할 명령을
// 정하게 두지 않기 위해서다.
ROCKS_STRUCT(Settings(Branch = "Editor", Section = "AIAgent"), DisplayName = "AI Agent",
             Help = "The agents of the AI Agent panel.")
struct AgentChatUserSettings {
    ROCKS_GENERATED_BODY()

    explicit AgentChatUserSettings(Allocator& allocator) noexcept
        : agent(allocator), customAgents(allocator) {
    }

    // 고른 에이전트의 이름이다. 비거나 없는 이름이면 목록의 첫 번째다.
    ROCKS_PROPERTY(Edit, UserConfig, Category = "Chat", DisplayName = "Agent",
                   Help = "The name of the agent that answers in the AI Agent panel. The panel "
                          "changes it too.")
    String agent;

    ROCKS_PROPERTY(Edit, UserConfig, Category = "Chat", DisplayName = "Custom Agents",
                   Help = "Agents to add to the list. Any program that supports the Agent Client "
                          "Protocol works. It runs with your permissions.")
    Array<AgentChatCustomAgent> customAgents;
};

} // namespace rocks::editor
