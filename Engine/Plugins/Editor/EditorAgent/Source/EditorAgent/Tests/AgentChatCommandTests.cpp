#include "../Private/AgentChatCommand.h"

#include <Core/Memory/SystemAllocator.h>
#include <TestSupport/Test.h>

using namespace rocks;

// 에이전트를 띄우는 명령의 시험이다.
namespace agent_chat_command_tests_file {

using editor::AgentChatCommand;

namespace {

// 인자 가운데 text의 자리다. 없으면 IndexNone이다.
usize Find(const AgentChatCommand& command, StringView text) noexcept {
    for (usize index = 0; index < command.arguments.Size(); ++index) {
        if (command.arguments[index].View() == text) {
            return index;
        }
    }

    return IndexNone;
}

} // namespace

TEST(AgentChatCommand_ClaudeHasNoWriteTools) {
    SystemAllocator allocator;
    AgentChatCommand command(allocator);
    REQUIRE(editor::BuildAgentChatCommand({.claude = "/bin/claude",
                                           .bridge = "/engine/RocksAgent",
                                           .directory = "/project",
                                           .editorProcess = 42,
                                           .session = "old"},
                                          command));
    CHECK(!command.acp);
    CHECK(command.program.View() == "/bin/claude");
    CHECK(command.directory.View() == "/project");
    const usize tools = Find(command, "--tools");
    const usize sources = Find(command, "--setting-sources");
    const usize servers = Find(command, "--mcp-config");
    const usize resume = Find(command, "--resume");
    REQUIRE(tools != IndexNone);
    REQUIRE(sources != IndexNone);
    REQUIRE(servers != IndexNone);
    REQUIRE(resume != IndexNone);
    CHECK(command.arguments[tools + 1].View() == "Read,Glob,Grep");
    CHECK(command.arguments[sources + 1].View() == "user");
    CHECK(command.arguments[servers + 1].View() ==
          R"({"mcpServers":{"rocks":{"command":"/engine/RocksAgent","args":["--process","42"]}}})");
    CHECK(command.arguments[resume + 1].View() == "old");
}

TEST(AgentChatCommand_SplitsCommandLine) {
    SystemAllocator allocator;
    AgentChatCommand command(allocator);
    REQUIRE(editor::BuildAgentChatCommand(
        {.commandLine = "  \"/my tools/agent\" --acp \"\"  a;b ", .bridge = "/engine/RocksAgent"},
        command));
    CHECK(command.acp);
    CHECK(!(command.program.View() == "/my tools/agent"));
    const usize count = command.arguments.Size();
    REQUIRE(count >= 4);
    CHECK(command.arguments[count - 4].View() == "/my tools/agent");
    CHECK(command.arguments[count - 3].View() == "--acp");
    CHECK(command.arguments[count - 2].IsEmpty());
    CHECK(command.arguments[count - 1].View() == "a;b");
    CHECK(Find(command, "--mcp-config") == IndexNone);

    const auto blank = editor::BuildAgentChatCommand({.commandLine = "   "}, command);
    REQUIRE(!blank);
    CHECK(blank.Error() == ErrorCode::InvalidArgument);
}

} // namespace agent_chat_command_tests_file
