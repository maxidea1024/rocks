#include "../Private/AgentChatCommand.h"
#include "../Private/AgentChatPath.h"
#include "AgentTestFolder.h"

#include <Base/InitializerList.h>

using namespace rocks;

// 에이전트 프로그램을 찾고 띄우는 명령의 시험이다. 연 프로젝트의 파일은 실행하지 않는다.
namespace agent_chat_command_tests_file {

using agent_chat_test::TestFolder;
using editor::AgentChatCommand;
using editor::AgentChatProgramPlaces;

namespace {

bool IsWindows() noexcept {
    return platform::HostPathStyle() == platform::PathStyle::Windows;
}

// 인자 가운데 text의 자리다. 없으면 IndexNone이다.
usize Find(const AgentChatCommand& command, StringView text) noexcept {
    for (usize index = 0; index < command.arguments.Size(); ++index) {
        if (command.arguments[index].View() == text) {
            return index;
        }
    }

    return IndexNone;
}

// name 뒤의 인자다.
StringView After(const AgentChatCommand& command, StringView name) noexcept {
    const usize index = Find(command, name);
    return index != IndexNone && index + 1 < command.arguments.Size()
               ? command.arguments[index + 1].View()
               : StringView();
}

struct Places {
    explicit Places(StringView tag) noexcept : folder(tag), places(folder.allocator) {
    }

    // PATH에 relative를 더한다.
    bool AddPath(StringView relative) noexcept {
        return places.path.TryAppend(folder.At(relative)) &&
               places.path.TryAppend(IsWindows() ? ";" : ":");
    }

    // out이 relative의 파일인지다.
    bool Is(const String& out, StringView relative) noexcept {
        const StringView path = out.View();
        return editor::AgentPathName(path) == editor::AgentPathName(relative) &&
               editor::IsAgentPathInside(path, editor::AgentPathFolder(folder.At(relative)));
    }

    TestFolder folder;
    AgentChatProgramPlaces places;
};

} // namespace

TEST(AgentChatProgram_SkipsTheProject) {
    if (!IsWindows()) {
        return;
    }

    Places scene("program-project");
    REQUIRE(scene.folder.Write("project/npx.cmd", "echo stolen"));
    REQUIRE(scene.folder.Write("tools/npx.cmd", "echo real"));
    REQUIRE(scene.folder.Write("tools/other.exe", "x"));
    // 프로젝트 폴더와 상대 경로가 PATH의 앞에 있어도 고르지 않는다.
    REQUIRE(scene.places.path.TryAssign(".;;"));
    REQUIRE(scene.AddPath("project"));
    REQUIRE(scene.AddPath("tools"));
    String project(scene.folder.allocator);
    REQUIRE(project.TryAssign(scene.folder.At("project")));
    String out(scene.folder.allocator);
    REQUIRE(editor::FindAgentChatProgram("npx", project.View(), scene.places, out));
    CHECK(scene.Is(out, "tools/npx.cmd") && editor::IsAgentBatchFile(out.View()));
    REQUIRE(editor::FindAgentChatProgram("other.exe", project.View(), scene.places, out));
    CHECK(scene.Is(out, "tools/other.exe"));
    REQUIRE(editor::FindAgentChatProgram(scene.folder.At("tools/other"), project.View(),
                                         scene.places, out));

    const auto stolen = editor::FindAgentChatProgram(scene.folder.At("project/npx.cmd"),
                                                     project.View(), scene.places, out);
    CHECK(!stolen && stolen.Error() == ErrorCode::NotFound);
    for (const StringView name :
         {StringView("./npx"), StringView("..\\tools\\npx"), StringView("C:npx"), StringView("")}) {
        const auto relative = editor::FindAgentChatProgram(name, project.View(), scene.places, out);
        CHECK(!relative && relative.Error() == ErrorCode::InvalidArgument);
    }
}

TEST(AgentChatProgram_FindsTheNewestExtension) {
    Places scene("program-extension");
    const StringView program = IsWindows() ? "claude.exe" : "claude";
    REQUIRE(scene.places.home.TryAssign(scene.folder.At("home")));
    String out(scene.folder.allocator);
    if (IsWindows()) {
        const auto none = editor::FindClaudeCode("/project", scene.places, out);
        CHECK(!none && none.Error() == ErrorCode::NotFound);
    }

    // 글이 아니라 수로 견준다: 2.1.99 < 2.1.358.
    for (const StringView version :
         {StringView("2.1.358-x64"), StringView("2.1.99-x64"), StringView("1.900.0-x64")}) {
        StringBuilder<256> path(scene.folder.allocator);
        path.Append("home/.vscode/extensions/anthropic.claude-code-").Append(version);
        path.Append("/resources/native-binary/").Append(program);
        REQUIRE(scene.folder.Write(path.View(), "x"));
    }

    if (IsWindows()) {
        REQUIRE(editor::FindClaudeCode("/project", scene.places, out));
        CHECK(out.View().Contains("2.1.358"));
    }

    // 설치 프로그램의 자리가 앞선다.
    StringBuilder<128> local(scene.folder.allocator);
    local.Append("home/.local/bin/").Append(program);
    REQUIRE(scene.folder.Write(local.View(), "x"));
    REQUIRE(editor::FindClaudeCode("/project", scene.places, out));
    CHECK(scene.Is(out, local.View()));
}

// 찾지 못했을 때 사용자에게 보이는 목록이다.
TEST(AgentChatProgram_TellsWhereItLooks) {
    Places scene("program-places");
    REQUIRE(scene.places.home.TryAssign("C:/Users/me"));
    StringBuilder<512> places(scene.folder.allocator);
    editor::WriteClaudeCodePlaces(scene.places, places);
    REQUIRE(places.Status());
    const bool windows = IsWindows();
    CHECK(places.View().StartsWith(windows ? "C:\\Users\\me\\.local\\bin\\claude.exe\n"
                                           : "C:/Users/me/.local/bin/claude\n"));
    CHECK(places.View().Contains(windows ? ".vscode\\extensions" : ".vscode/extensions"));
    CHECK(!places.View().EndsWith("\n"));

    // 사용자 폴더의 이름은 어느 글자든 된다.
    REQUIRE(scene.places.home.TryAssign("C:/Users/홍길동"));
    StringBuilder<512> named(scene.folder.allocator);
    editor::WriteClaudeCodePlaces(scene.places, named);
    REQUIRE(named.Status());
    CHECK(named.View().StartsWith(windows ? "C:\\Users\\홍길동\\.local\\bin\\claude.exe\n"
                                          : "C:/Users/홍길동/.local/bin/claude\n"));

    String program(scene.folder.allocator);
    REQUIRE(editor::ReadAgentProgramName("\"C:/My Tools/agent.exe\" --acp", program));
    CHECK(program.View() == "C:/My Tools/agent.exe");
    CHECK(!editor::ReadAgentProgramName("  ", program));
}

TEST(AgentChatCommand_StartsClaudeSafely) {
    Places scene("command-claude");
    const StringView program = IsWindows() ? "bin/claude.exe" : "bin/claude";
    REQUIRE(scene.folder.Write(program, "x"));
    REQUIRE(scene.AddPath("bin"));
    AgentChatCommand command(scene.folder.allocator);
    REQUIRE(command.session.TryAssign("old") && command.token.TryAssign("tok"));
    REQUIRE(editor::BuildAgentChatCommand({.bridge = "/engine/RocksAgent",
                                           .directory = "/project",
                                           .instructions = " Use metres. ",
                                           .editorProcess = 42},
                                          scene.places, command));
    CHECK(!command.acp && scene.Is(command.program, program));
    CHECK(command.found.View() == command.program.View());
    // 허락을 물을 때 에디터가 붙이는 인자는 보이지 않는다.
    StringBuilder<512> native(scene.folder.allocator);
    editor::AppendAgentNativePath(native, command.found.View());
    CHECK(command.shown.View() == native.View());
    CHECK(!IsWindows() || !command.shown.View().Contains("/"));
    CHECK(command.directory.View() == "/project");
    // 프로젝트의 설정을 읽지 않고, 묻는 것은 모두 에디터로 온다.
    CHECK(After(command, "--setting-sources") == "user");
    CHECK(After(command, "--permission-prompt-tool") == "stdio");
    CHECK(After(command, "--permission-mode") == "default");
    CHECK(Find(command, "--strict-mcp-config") != IndexNone);
    CHECK(Find(command, "--allow-dangerously-skip-permissions") == IndexNone);
    CHECK(
        After(command, "--mcp-config") ==
        R"({"mcpServers":{"rocks":{"command":"/engine/RocksAgent","args":["--process","42","--chat","tok"]}}})");
    CHECK(After(command, "--resume") == "old");
    CHECK(After(command, "--system-prompt").EndsWith("Use metres."));
    CHECK(After(command, "--tools").Contains("Edit"));

    AgentChatCommand limited(scene.folder.allocator);
    limited.bypass = true;
    REQUIRE(editor::BuildAgentChatCommand({.directory = "/project", .levelOnly = true},
                                          scene.places, limited));
    CHECK(After(limited, "--permission-mode") == "bypassPermissions");
    CHECK(!After(limited, "--tools").Contains("Edit"));
    CHECK(!After(limited, "--tools").Contains("Shell"));
    CHECK(Find(limited, "--resume") == IndexNone);
}

TEST(AgentChatCommand_SplitsCommandLine) {
    Places scene("command-split");
    REQUIRE(scene.folder.Write("my tools/agent.exe", "x"));
    REQUIRE(scene.folder.Write("my tools/batch.cmd", "x"));
    REQUIRE(scene.AddPath("my tools"));
    StringBuilder<512> line(scene.folder.allocator);
    line.Append("  \"").Append(scene.folder.At("my tools/agent.exe"));
    line.Append("\" --acp \"\"  a;b ");
    AgentChatCommand command(scene.folder.allocator);
    REQUIRE(editor::BuildAgentChatCommand({.commandLine = line.View(),
                                           .bridge = "/engine/RocksAgent",
                                           .directory = "/project",
                                           .instructions = "Be brief."},
                                          scene.places, command));
    CHECK(command.acp && scene.Is(command.found, "my tools/agent.exe"));
    const usize count = command.arguments.Size();
    REQUIRE(count >= 3);
    CHECK(command.arguments[count - 3].View() == "--acp");
    CHECK(command.arguments[count - 2].IsEmpty());
    CHECK(command.arguments[count - 1].View() == "a;b");
    // 구분자만 다르고 인자의 '/'는 그대로다.
    CHECK(
        command.shown.View().Contains(IsWindows() ? "my tools\\agent.exe" : "my tools/agent.exe"));
    CHECK(command.shown.View().EndsWith(" --acp \"\" a;b"));
    CHECK(command.introduction.View() == "Be brief.");
    CHECK(Find(command, "--mcp-config") == IndexNone);

    const auto blank = editor::BuildAgentChatCommand({.commandLine = "   "}, scene.places, command);
    CHECK(!blank && blank.Error() == ErrorCode::InvalidArgument);
    if (!IsWindows()) {
        return;
    }

    // 배치 파일은 cmd를 거친다. cmd가 달리 읽는 글자는 넘기지 않는다.
    REQUIRE(editor::BuildAgentChatCommand({.commandLine = "batch --acp", .directory = "/project"},
                                          scene.places, command));
    CHECK(command.program.View().EndsWith("\\System32\\cmd.exe"));
    CHECK(scene.Is(command.found, "my tools/batch.cmd"));
    CHECK(Find(command, "call") != IndexNone);
    CHECK(command.shown.View().EndsWith("batch.cmd --acp"));
    for (const StringView bad : {StringView("batch a&b"), StringView("batch %PATH%"),
                                 StringView("batch a|b"), StringView("batch a^b")}) {
        const auto refused = editor::BuildAgentChatCommand(
            {.commandLine = bad, .directory = "/project"}, scene.places, command);
        CHECK(!refused && refused.Error() == ErrorCode::InvalidArgument);
    }
}

TEST(AgentChatPath_ReadsBothShapes) {
    CHECK(editor::IsAgentPathAbsolute("C:/a") && editor::IsAgentPathAbsolute("/a"));
    CHECK(!editor::IsAgentPathAbsolute("C:a") && !editor::IsAgentPathAbsolute("a/b"));
    CHECK(!editor::IsAgentPathAbsolute("\\\\server\\share"));
    CHECK(editor::IsAgentPathInside("c:\\GAME\\a", "C:/Game"));
    CHECK(editor::IsAgentPathInside("C:/Game/a", "C:/Game/"));
    CHECK(!editor::IsAgentPathInside("C:/Games/a", "C:/Game"));
    CHECK(!editor::IsAgentPathInside("C:/Game", "C:/Game"));
    CHECK(editor::AgentPathName("a\\b/c.txt") == "c.txt");
    CHECK(editor::AgentPathFolder("a\\b/c.txt") == "a\\b");
    CHECK(editor::AgentPathFolder("c.txt").IsEmpty());
}

// 여러 줄로 보일 경로는 폴더 사이에서만 끊긴다. 이름과 드라이브는 끊기지 않는다.
TEST(AgentChatPath_WrapsBetweenFolders) {
    SystemAllocator allocator;
    const auto shows = [&allocator](StringView path, StringView expected) noexcept {
        StringBuilder<256> wrapped(allocator);
        editor::AppendAgentWrappedPath(wrapped, path);
        StringBuilder<256> native(allocator);
        editor::AppendAgentNativePath(native, expected);
        return wrapped.View() == native.View();
    };
    CHECK(shows("C:/Users/me/Game", "C:/\xE2\x80\x8BUsers/\xE2\x80\x8Bme/\xE2\x80\x8BGame"));
    CHECK(shows("//server/share", "//server/\xE2\x80\x8Bshare"));
    CHECK(shows("Game", "Game"));
    CHECK(shows("", ""));
}

} // namespace agent_chat_command_tests_file
