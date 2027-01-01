#pragma once

#include <Core/Containers/Array.h>
#include <Core/Text/String.h>
#include <Meta/Annotations.h>

namespace rocks::editor {

// 새 대화가 시작하는 모드다. 아무것도 묻지 않는 모드는 대화마다 따로 고르게 하려고 여기에 없다.
ROCKS_ENUM()
enum class AgentChatDefaultMode : uint8 {
    // 레벨도 파일도 고칠 때마다 묻는다.
    Manual ROCKS_ENUMERATOR(DisplayName = "Manual") = 0,
    // 레벨은 묻지 않고 고친다. 실행 취소할 수 있다.
    EditLevel ROCKS_ENUMERATOR(DisplayName = "Edit Level") = 1,
    // 프로젝트의 글 파일도 묻지 않고 고친다.
    AcceptEdits ROCKS_ENUMERATOR(DisplayName = "Accept Edits") = 2,
    // 고치지 않고 계획부터 세운다.
    Plan ROCKS_ENUMERATOR(DisplayName = "Plan") = 3,
    // 언제 물을지 에이전트가 정한다.
    Auto ROCKS_ENUMERATOR(DisplayName = "Auto") = 4
};

// 입력 칸에서 말을 보내는 키다.
ROCKS_ENUM()
enum class AgentChatSendKey : uint8 {
    // Shift+Enter가 줄을 바꾼다.
    Enter ROCKS_ENUMERATOR(DisplayName = "Enter") = 0,
    // Enter가 줄을 바꾼다.
    ControlEnter ROCKS_ENUMERATOR(DisplayName = "Ctrl+Enter") = 1
};

// Assistant 창의 모양이다.
ROCKS_ENUM()
enum class AgentChatLook : uint8 {
    // 단색 바탕이다.
    Solid ROCKS_ENUMERATOR(DisplayName = "Solid") = 0,
    // 떠 있는 것(제목 줄, 입력 칸, 카드, 메뉴)이 유리이고 대화가 그 밑으로 지나간다.
    Glass ROCKS_ENUMERATOR(DisplayName = "Glass") = 1
};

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
    ROCKS_PROPERTY(
        Edit, Category = "Agent", DisplayName = "Command",
        Help = "The command that starts the agent in Agent Client Protocol mode, for "
               "example: opencode acp. Put a path with spaces in double quotes. This is saved "
               "as plain text, so do not write passwords or keys here.")
    String command;
};

// Assistant 창의 사용자 설정이다(Docs/Design/EditorAgent). Editor Preferences의 Assistant 절에 서고
// 바꾼 값은 사용자 층에 저장된다. EditorAgent 모듈이 등록하고 AgentChatSelection이 읽는다.
//
// 프로젝트가 정한 customAgents, defaultMode, levelOnlyTools, extraInstructions, allowedPrograms는
// 쓰지 않는다. 연 프로젝트가 사용자의 컴퓨터에서 실행할 명령이나 그 권한을 정하게 두지 않기
// 위해서다.
ROCKS_STRUCT(Settings(Branch = "Editor", Section = "AIAgent"), DisplayName = "Assistant",
             Help = "The AI agents of the Assistant window and what they may do.")
struct AgentChatUserSettings {
    ROCKS_GENERATED_BODY()

    explicit AgentChatUserSettings(Allocator& allocator) noexcept
        : agent(allocator), customAgents(allocator), extraInstructions(allocator),
          allowedPrograms(allocator) {
    }

    // 고른 에이전트의 이름이다. 비거나 없는 이름이면 목록의 첫 번째다.
    ROCKS_PROPERTY(Edit, UserConfig, Category = "Chat", DisplayName = "Agent",
                   Help = "The name of the agent that answers in the Assistant window. The window "
                          "changes it too.")
    String agent;

    ROCKS_PROPERTY(Edit, UserConfig, Category = "Chat", DisplayName = "Custom Agents",
                   Help = "Agents to add to the list. Any program that supports the Agent Client "
                          "Protocol works. It runs with your permissions.")
    Array<AgentChatCustomAgent> customAgents;

    ROCKS_PROPERTY(Edit, UserConfig, Category = "Chat", DisplayName = "Default Mode",
                   Help = "What an agent may do without asking in a new chat. You can change the "
                          "mode of a chat below its text box.")
    AgentChatDefaultMode defaultMode = AgentChatDefaultMode::EditLevel;

    ROCKS_PROPERTY(Edit, UserConfig, Category = "Chat", DisplayName = "Level Tools Only",
                   Help = "Gives Claude Code only the tools that read and edit the level. It "
                          "cannot read files, edit files or run commands.")
    bool levelOnlyTools = false;

    ROCKS_PROPERTY(Edit, UserConfig, Category = "Chat", DisplayName = "Extra Instructions",
                   Help = "Text that every new chat gives to the agent, for example how you name "
                          "actors.")
    String extraInstructions;

    ROCKS_PROPERTY(Edit, UserConfig, Category = "Appearance", DisplayName = "Look",
                   Help = "Glass lets the chat show through the title bar, the text box and the "
                          "menus. It uses a little more of the graphics card.")
    AgentChatLook look = AgentChatLook::Solid;

    ROCKS_PROPERTY(Edit, UserConfig, Category = "Text Box", DisplayName = "Send With",
                   Help = "The key that sends a message. The other one starts a new line.")
    AgentChatSendKey sendKey = AgentChatSendKey::Enter;

    ROCKS_PROPERTY(Edit, UserConfig, Category = "Text Box", DisplayName = "Attach Selection",
                   Help = "Tells the agent which actors are selected when you send a message.")
    bool attachSelection = true;

    // 옆줄을 펼쳐 두었는지다. 창이 바꾼다.
    ROCKS_PROPERTY(UserConfig)
    bool showsChats = false;

    // 실행해도 된다고 사용자가 정한 것이다(AgentChatPermission의 열쇠).
    ROCKS_PROPERTY(Edit, UserConfig, Category = "Permissions", DisplayName = "Allowed Programs",
                   Help = "The agent programs that you allowed to run, with the project. Remove a "
                          "line to be asked again.")
    Array<String> allowedPrograms;
};

} // namespace rocks::editor
