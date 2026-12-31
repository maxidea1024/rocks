#include "AgentChatCommand.h"

#include <Core/Move.h>
#include <Core/Text/Json.h>
#include <Core/Text/StringBuilder.h>
#include <Platform/File.h>
#include <Platform/Path.h>

#include <stdio.h>
#include <string.h>

namespace rocks::editor {

namespace {

constexpr usize ProgramFolderBytes = 1024;

// 기본 지시문을 통째로 바꾼다. 기본 지시문은 코드 작업용이고 길다.
constexpr StringView AgentChatInstructions =
    "You are the assistant in the chat window of the Rocks Strata game editor. Read and change the "
    "open level with the rocks tools; the user sees every edit at once and can undo it. You can "
    "read project files but not write them. You cannot save the level: tell the user when they "
    "should. Act on clear requests without asking first. Reply in the user's language, briefly, "
    "in Markdown.";

// 설치 프로그램이 두는 자리다. folder가 비면 path가 절대 경로다.
struct ProgramPlace {
    bool inStandardDirectory;
    platform::StandardDirectory directory;
    const char* path;
};

constexpr ProgramPlace WindowsPlaces[] = {
    {true, platform::StandardDirectory::Home, "/.local/bin/claude.exe"},
    {true, platform::StandardDirectory::UserCache, "/Microsoft/WinGet/Links/claude.exe"},
};

constexpr ProgramPlace PosixPlaces[] = {
    {true, platform::StandardDirectory::Home, "/.local/bin/claude"},
    {false, platform::StandardDirectory::Home, "/opt/homebrew/bin/claude"},
    {false, platform::StandardDirectory::Home, "/usr/local/bin/claude"},
};

constexpr const char* WindowsShell = "C:/Windows/System32/cmd.exe";
constexpr const char* PosixShells[] = {"/bin/zsh", "/bin/bash", "/bin/sh"};

bool IsFile(const char* path) noexcept {
    bool exists = false;
    return platform::PhysicalFileSystem().FileExists(path, strlen(path), exists) && exists;
}

bool TryPlace(const ProgramPlace& place, char* out, usize capacity) noexcept {
    char folder[ProgramFolderBytes] = {};
    if (place.inStandardDirectory) {
        usize bytes = 0;
        if (!platform::GetStandardDirectory(place.directory, folder, sizeof(folder), bytes)) {
            return false;
        }
    }

    const int written = snprintf(out, capacity, "%s%s", folder, place.path);
    if (written <= 0 || static_cast<usize>(written) >= capacity) {
        return false;
    }

    return IsFile(out);
}

Result<void> Add(AgentChatCommand& command, StringView argument) noexcept {
    String text(command.program.GetAllocator());
    if (auto assigned = text.TryAssign(argument); !assigned) {
        return assigned;
    }

    return command.arguments.TryPushBack(Move(text));
}

// 이 대화만 쓰는 MCP 설정이다. 이 에디터의 연결 프로그램 하나가 들어 있다.
Result<void> WriteServers(const AgentChatCommandArgs& args, StringBuilderBase& out) noexcept {
    char process[16];
    const int bytes = snprintf(process, sizeof(process), "%u", args.editorProcess);
    JsonWriter json(out, JsonWriterOptions{.compact = true});
    // 첫 오류는 Finish가 돌려준다.
    static_cast<void>(json.BeginObject());
    static_cast<void>(json.Key("mcpServers"));
    static_cast<void>(json.BeginObject());
    static_cast<void>(json.Key("rocks"));
    static_cast<void>(json.BeginObject());
    static_cast<void>(json.Key("command"));
    static_cast<void>(json.String(args.bridge));
    static_cast<void>(json.Key("args"));
    static_cast<void>(json.BeginArray());
    static_cast<void>(json.String("--process"));
    static_cast<void>(json.String(StringView(process, static_cast<usize>(bytes))));
    static_cast<void>(json.EndArray());
    static_cast<void>(json.EndObject());
    static_cast<void>(json.EndObject());
    static_cast<void>(json.EndObject());
    return json.Finish();
}

// 뒤에 붙일 토큰을 셸이 그대로 실행하게 한다. 토큰은 셸 문법으로 다시 읽히지 않는다.
Result<void> UseShell(AgentChatCommand& command) noexcept {
    const bool windows = platform::HostPathStyle() == platform::PathStyle::Windows;
    const char* shell = WindowsShell;
    for (usize index = 0; !windows && index < Span<const char* const>(PosixShells).Size();
         ++index) {
        shell = PosixShells[index];
        if (IsFile(shell)) {
            break;
        }
    }

    // POSIX: 로그인·대화형 시작 파일이 PATH를 정한다. Windows: call이 있어야 따옴표로 시작하는
    // 토큰을 cmd가 벗겨 내지 않는다.
    const StringView windowsArguments[] = {"/d", "/c", "call"};
    const StringView posixArguments[] = {"-ilc", "exec \"$0\" \"$@\""};
    const Span<const StringView> arguments =
        windows ? Span<const StringView>(windowsArguments) : Span<const StringView>(posixArguments);
    Result<void> built = command.program.TryAssign(StringView(shell));
    for (const StringView argument : arguments) {
        if (built) {
            built = Add(command, argument);
        }
    }

    return built;
}

// 명령줄을 빈칸으로 나눈다. 큰따옴표 안의 빈칸은 나누지 않는다. 역슬래시는 보통 글자다.
Result<void> AddCommandLine(StringView line, AgentChatCommand& command) noexcept {
    StringBuilder<256> token(command.program.GetAllocator());
    const usize before = command.arguments.Size();
    bool open = false;
    bool quoted = false;
    for (usize index = 0; index <= line.ByteCount(); ++index) {
        const char character = index < line.ByteCount() ? line.Data()[index] : ' ';
        if (index < line.ByteCount() && (quoted || (character != ' ' && character != '\t'))) {
            open = true;
            if (character == '"') {
                quoted = !quoted;
            } else {
                token.Append(StringView(&line.Data()[index], 1));
            }

            continue;
        }

        if (open) {
            Result<void> added = token.Status();
            if (added) {
                added = Add(command, token.View());
            }

            if (!added) {
                return added;
            }
        }

        token.Clear();
        open = false;
    }

    return command.arguments.Size() == before ? Result<void>::Failure(ErrorCode::InvalidArgument)
                                              : Result<void>::Success();
}

Result<void> AddClaudeArguments(const AgentChatCommandArgs& args,
                                AgentChatCommand& command) noexcept {
    StringBuilder<1024> servers(command.program.GetAllocator());
    if (auto written = WriteServers(args, servers); !written) {
        return written;
    }

    const StringView arguments[] = {
        "-p",
        "--input-format",
        "stream-json",
        "--output-format",
        "stream-json",
        "--verbose",
        "--include-partial-messages",
        "--setting-sources",
        "user",
        "--disable-slash-commands",
        "--tools",
        "Read,Glob,Grep",
        "--allowedTools",
        "mcp__rocks",
        "--permission-mode",
        "default",
        "--strict-mcp-config",
        "--mcp-config",
        servers.View().TrimAscii(),
        "--system-prompt",
        AgentChatInstructions,
    };
    Result<void> built = Result<void>::Success();
    for (const StringView argument : arguments) {
        if (built) {
            built = Add(command, argument);
        }
    }

    if (built && !args.session.IsEmpty()) {
        built = Add(command, "--resume");
        if (built) {
            built = Add(command, args.session);
        }
    }

    return built;
}

} // namespace

Result<void> BuildAgentChatCommand(const AgentChatCommandArgs& args,
                                   AgentChatCommand& command) noexcept {
    command.arguments.Clear();
    command.acp = !args.commandLine.IsEmpty();
    command.editorProcess = args.editorProcess;
    Result<void> built = command.directory.TryAssign(args.directory);
    if (built) {
        built = command.bridge.TryAssign(args.bridge);
    }

    if (built) {
        built = command.session.TryAssign(args.session);
    }

    if (built) {
        built = command.acp || args.claude.IsEmpty() ? UseShell(command)
                                                     : command.program.TryAssign(args.claude);
    }

    if (built && command.acp) {
        return AddCommandLine(args.commandLine, command);
    }

    if (built && args.claude.IsEmpty()) {
        built = Add(command, "claude");
    }

    return built ? AddClaudeArguments(args, command) : Move(built);
}

bool FindAgentChatProgram(char* out, usize capacity) noexcept {
    const bool windows = platform::HostPathStyle() == platform::PathStyle::Windows;
    const Span<const ProgramPlace> places =
        windows ? Span<const ProgramPlace>(WindowsPlaces) : Span<const ProgramPlace>(PosixPlaces);
    for (const ProgramPlace& place : places) {
        if (TryPlace(place, out, capacity)) {
            return true;
        }
    }

    return false;
}

} // namespace rocks::editor
