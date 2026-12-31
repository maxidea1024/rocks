#include "AgentChatProgram.h"

#include "AgentChatPath.h"

#include <Base/InitializerList.h>
#include <Core/Text/StringBuilder.h>
#include <Platform/Environment.h>
#include <Platform/File.h>
#include <Platform/Path.h>

namespace rocks::editor {

namespace {

constexpr usize FolderBytes = 1024;
// Windows의 환경 변수 하나는 32767자를 넘지 못한다.
constexpr usize VariableBytes = usize{128} << 10;

constexpr StringView ClaudePackage = "/node_modules/@anthropic-ai/claude-code/bin/claude.exe";
constexpr StringView ClaudeExtension = "anthropic.claude-code-";
constexpr StringView EditorExtensions[] = {"/.vscode/extensions", "/.vscode-insiders/extensions",
                                           "/.cursor/extensions"};

bool IsWindows() noexcept {
    return platform::HostPathStyle() == platform::PathStyle::Windows;
}

bool IsFile(StringView path) noexcept {
    bool exists = false;
    return platform::PhysicalFileSystem().FileExists(path.Data(), path.ByteCount(), exists) &&
           exists;
}

Result<void> ReadFolder(platform::StandardDirectory kind, String& out) noexcept {
    char folder[FolderBytes];
    usize bytes = 0;
    if (!platform::GetStandardDirectory(kind, folder, sizeof(folder), bytes)) {
        out.Clear();
        return Result<void>::Success();
    }

    return out.TryAssign(StringView(folder, bytes));
}

Result<void> ReadVariable(const char* name, String& out) noexcept {
    out.Clear();
    Array<char> buffer(out.GetAllocator());
    if (auto sized = buffer.TryResize(VariableBytes); !sized) {
        return sized;
    }

    usize bytes = 0;
    if (!platform::ReadEnvironmentVariable(name, buffer.Data(), buffer.Size(), bytes)) {
        return Result<void>::Success();
    }

    return out.TryAssign(StringView(buffer.Data(), bytes));
}

// 써도 되는 파일이면 out에 쓴다. 없으면 NotFound다.
Result<void> Take(const StringBuilderBase& path, StringView project, String& out) noexcept {
    if (auto status = path.Status(); !status) {
        return status;
    }

    if (IsAgentPathInside(path.View(), project) || !IsFile(path.View())) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    return out.TryAssign(path.View());
}

bool IsMissing(const Result<void>& found) noexcept {
    return !found && found.Error() == ErrorCode::NotFound;
}

// folder에서 name을 실행할 수 있는 이름으로 찾는다.
Result<void> TakeFrom(StringView folder, StringView name, StringView project,
                      String& out) noexcept {
    static constexpr StringView Extensions[] = {".exe", ".cmd", ".bat"};
    Result<void> found = Result<void>::Failure(ErrorCode::NotFound);
    const bool named = name.EndsWith(".exe") || IsAgentBatchFile(name);
    for (const StringView extension : Extensions) {
        StringBuilder<512> path(out.GetAllocator());
        path.Append(folder).Append("/").Append(name).Append(named ? StringView() : extension);
        found = Take(path, project, out);
        if (named || !IsMissing(found)) {
            break;
        }
    }

    return found;
}

// PATH의 항목을 앞에서부터 본다. visit이 NotFound 밖의 결과를 돌려주면 그만한다.
template <typename Visitor>
Result<void> ForEachPathFolder(StringView path, Visitor&& visit) noexcept {
    const char separator = IsWindows() ? ';' : ':';
    usize begin = 0;
    for (usize index = 0; index <= path.ByteCount(); ++index) {
        if (index != path.ByteCount() && path.Data()[index] != separator) {
            continue;
        }

        StringView folder = path.SliceBytes(begin, index - begin).TrimAscii();
        begin = index + 1;
        if (folder.ByteCount() > 1 && folder.StartsWith("\"") && folder.EndsWith("\"")) {
            folder = folder.SliceBytes(1, folder.ByteCount() - 2);
        }

        while (folder.ByteCount() > 1 &&
               IsAgentPathSeparator(folder.Data()[folder.ByteCount() - 1])) {
            folder = folder.SliceBytes(0, folder.ByteCount() - 1);
        }

        // 상대 경로 항목은 연 프로젝트의 폴더를 가리킬 수 있다.
        if (!IsAgentPathAbsolute(folder)) {
            continue;
        }

        if (Result<void> visited = visit(folder); !IsMissing(visited)) {
            return visited;
        }
    }

    return Result<void>::Failure(ErrorCode::NotFound);
}

// "2.1.358-win32-x64"와 같은 판을 견준다. left가 더 새 판이면 양수다.
int CompareVersions(StringView left, StringView right) noexcept {
    usize a = 0;
    usize b = 0;
    const auto number = [](StringView text, usize& index) noexcept {
        uint64 value = 0;
        while (index < text.ByteCount() && text.Data()[index] >= '0' && text.Data()[index] <= '9') {
            value = value * 10 + static_cast<uint64>(text.Data()[index++] - '0');
        }

        return value;
    };
    for (;;) {
        const uint64 first = number(left, a);
        const uint64 second = number(right, b);
        if (first != second) {
            return first > second ? 1 : -1;
        }

        const bool more = a < left.ByteCount() && left.Data()[a] == '.';
        if (!more || b >= right.ByteCount() || right.Data()[b] != '.') {
            return more ? 1 : 0;
        }

        ++a;
        ++b;
    }
}

// 확장 폴더에서 가장 새 판의 이름을 찾는다.
struct NewestExtension {
    explicit NewestExtension(Allocator& allocator) noexcept : name(allocator) {
    }

    static bool Visit(const platform::DirectoryEntry& entry, void* context) noexcept {
        auto& newest = *static_cast<NewestExtension*>(context);
        const StringView name(entry.name, entry.nameBytes);
        if (!name.StartsWith(ClaudeExtension)) {
            return true;
        }

        const usize head = ClaudeExtension.ByteCount();
        const StringView version = name.SliceBytes(head, name.ByteCount() - head);
        const StringView known =
            newest.name.IsEmpty()
                ? StringView()
                : newest.name.View().SliceBytes(head, newest.name.ByteCount() - head);
        if (known.IsEmpty() || CompareVersions(version, known) > 0) {
            newest.failed = !newest.name.TryAssign(name);
        }

        return !newest.failed;
    }

    String name;
    bool failed = false;
};

Result<void> FindExtension(StringView project, StringView home, String& out) noexcept {
    const StringView program = IsWindows() ? "claude.exe" : "claude";
    for (const StringView place : EditorExtensions) {
        StringBuilder<512> path(out.GetAllocator());
        path.Append(home).Append(place);
        if (auto status = path.Status(); !status) {
            return status;
        }

        NewestExtension newest(out.GetAllocator());
        // 없는 폴더면 찾은 것이 없을 뿐이다.
        static_cast<void>(platform::PhysicalFileSystem().EnumerateDirectory(
            path.View().Data(), path.View().ByteCount(), &NewestExtension::Visit, &newest));
        if (newest.failed) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        if (newest.name.IsEmpty()) {
            continue;
        }

        path.Append("/").Append(newest.name.View()).Append("/resources/native-binary/");
        path.Append(program);
        if (Result<void> found = Take(path, project, out); !IsMissing(found)) {
            return found;
        }
    }

    return Result<void>::Failure(ErrorCode::NotFound);
}

// 설치 프로그램이 Claude Code를 두는 자리다. folder는 비어 있지 않다.
template <typename Visitor>
void ForEachClaudePlace(const AgentChatProgramPlaces& places, Visitor&& visit) noexcept {
    struct Place {
        StringView folder;
        StringView rest;
    };

    const Place windowsPlaces[] = {
        {places.home.View(), "/.local/bin/claude.exe"},
        {places.cache.View(), "/Microsoft/WinGet/Links/claude.exe"},
    };
    const Place posixPlaces[] = {
        {places.home.View(), "/.local/bin/claude"},
        {"/opt/homebrew/bin", "/claude"},
        {"/usr/local/bin", "/claude"},
    };
    for (const Place& place :
         IsWindows() ? Span<const Place>(windowsPlaces) : Span<const Place>(posixPlaces)) {
        if (!place.folder.IsEmpty()) {
            visit(place.folder, place.rest);
        }
    }
}

Result<void> TakePlace(StringView folder, StringView rest, StringView project,
                       String& out) noexcept {
    StringBuilder<512> path(out.GetAllocator());
    path.Append(folder).Append(rest);
    return Take(path, project, out);
}

} // namespace

Result<void> AgentChatProgramPlaces::ReadFromSystem() noexcept {
    Result<void> read = ReadVariable("PATH", path);
    if (read) {
        read = ReadFolder(platform::StandardDirectory::Home, home);
    }

    if (read) {
        read = ReadFolder(platform::StandardDirectory::UserCache, cache);
    }

    return read ? ReadVariable("SystemRoot", system) : Move(read);
}

bool IsAgentBatchFile(StringView path) noexcept {
    return path.EndsWith(".cmd") || path.EndsWith(".bat");
}

Result<void> FindAgentChatProgram(StringView name, StringView project,
                                  const AgentChatProgramPlaces& places, String& out) noexcept {
    if (IsAgentPathAbsolute(name)) {
        const StringView folder = AgentPathFolder(name);
        return TakeFrom(folder, AgentPathName(name), project, out);
    }

    if (name.IsEmpty() || AgentPathName(name) != name || name.Contains(":")) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    return ForEachPathFolder(places.path.View(), [&](StringView folder) noexcept {
        return TakeFrom(folder, name, project, out);
    });
}

Result<void> FindClaudeCode(StringView project, const AgentChatProgramPlaces& places,
                            String& out) noexcept {
    const bool windows = IsWindows();
    // npm이 PATH에 두는 claude.cmd는 JSON 인자를 cmd로 넘기지 못하므로 그 옆의 프로그램을 쓴다.
    Result<void> found = ForEachPathFolder(places.path.View(), [&](StringView folder) noexcept {
        Result<void> here = TakePlace(folder, windows ? "/claude.exe" : "/claude", project, out);
        return windows && IsMissing(here) ? TakePlace(folder, ClaudePackage, project, out)
                                          : Move(here);
    });
    ForEachClaudePlace(places, [&](StringView folder, StringView rest) noexcept {
        if (IsMissing(found)) {
            found = TakePlace(folder, rest, project, out);
        }
    });

    return IsMissing(found) && !places.home.IsEmpty()
               ? FindExtension(project, places.home.View(), out)
               : Move(found);
}

void WriteClaudeCodePlaces(const AgentChatProgramPlaces& places, StringBuilderBase& out) noexcept {
    const auto write = [&out](StringView folder, StringView rest) noexcept {
        out.Append(out.IsEmpty() ? "" : "\n");
        for (const StringView part : {folder, rest}) {
            // 글자가 여러 byte일 수 있어 '/' 사이를 통째로 붙인다.
            usize begin = 0;
            for (usize index = 0; IsWindows() && index < part.ByteCount(); ++index) {
                if (part.Data()[index] == '/') {
                    out.Append(part.SliceBytes(begin, index - begin)).Append("\\");
                    begin = index + 1;
                }
            }

            out.Append(part.SliceBytes(begin, part.ByteCount() - begin));
        }
    };
    ForEachClaudePlace(places, write);
    for (const StringView place : EditorExtensions) {
        if (!places.home.IsEmpty()) {
            write(places.home.View(), place);
        }
    }
}

} // namespace rocks::editor
