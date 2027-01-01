#include "AgentChatToolReading.h"

#include "AgentChatJson.h"

#include <Core/Move.h>
#include <Core/Text/StringBuilder.h>

namespace rocks::editor {

namespace {

constexpr StringView LevelTools[] = {"state", "find", "get",    "edit", "select",
                                     "undo",  "view", "assets", "log"};
constexpr StringView LevelToolMarks[] = {"rocks__", "rocks/", "rocks."};
constexpr usize SubjectBytes = 240;

StringView FirstText(JsonValue input, Span<const StringView> keys) noexcept {
    for (const StringView key : keys) {
        if (const StringView text = AgentChatTextOf(input.Find(key)); !text.IsEmpty()) {
            return text;
        }
    }

    return {};
}

StringView LastPathPart(StringView path) noexcept {
    for (usize index = path.ByteCount(); index > 0; --index) {
        const char character = path.Data()[index - 1];
        if (character == '/' || character == '\\') {
            return path.SliceBytes(index, path.ByteCount() - index);
        }
    }

    return path;
}

uint32 CountIn(JsonValue input, StringView key) noexcept {
    const JsonValue list = input.Find(key);
    return list.IsArray() ? static_cast<uint32>(list.Size()) : 0;
}

StringView LevelSubject(JsonValue input, AgentChatTool& tool) noexcept {
    const StringView name = tool.name.View();
    if (name == "edit") {
        tool.count = CountIn(input, "ops");
        return AgentChatTextOf(input.Find("title"));
    }

    if (name == "get" || name == "select") {
        tool.count = CountIn(input, "ids");
        return {};
    }

    constexpr StringView Keys[] = {"name", "type", "types", "query", "folder", "level"};
    return FirstText(input, Keys);
}

StringView SubjectOf(JsonValue input, AgentChatTool& tool) noexcept {
    constexpr StringView PathKeys[] = {"file_path", "path", "filePath", "notebook_path",
                                       "abs_path"};
    constexpr StringView SearchKeys[] = {"pattern", "query", "path"};
    constexpr StringView FetchKeys[] = {"url", "query"};
    switch (tool.kind) {
    case AgentChatToolKind::Level:
        return LevelSubject(input, tool);
    case AgentChatToolKind::Read:
    case AgentChatToolKind::Edit:
    case AgentChatToolKind::Delete:
    case AgentChatToolKind::Move:
        return LastPathPart(FirstText(input, PathKeys));
    case AgentChatToolKind::Search:
        return FirstText(input, SearchKeys);
    case AgentChatToolKind::Command:
        return AgentChatCommandOf(input);
    case AgentChatToolKind::Fetch:
        return FirstText(input, FetchKeys);
    case AgentChatToolKind::Think:
    case AgentChatToolKind::Other:
        break;
    }

    return {};
}

} // namespace

StringView AgentChatLevelToolOf(StringView name) noexcept {
    for (const StringView mark : LevelToolMarks) {
        const usize at = name.Find(mark);
        if (at == IndexNone) {
            continue;
        }

        const usize begin = at + mark.ByteCount();
        const StringView rest = name.SliceBytes(begin, name.ByteCount() - begin);
        for (const StringView tool : LevelTools) {
            if (rest.StartsWith(tool, StringComparison::CaseSensitive)) {
                return tool;
            }
        }
    }

    if (name.Contains("(rocks ")) {
        for (const StringView tool : LevelTools) {
            if (name.StartsWith(tool, StringComparison::CaseSensitive)) {
                return tool;
            }
        }
    }

    return {};
}

StringView AgentChatCommandOf(JsonValue input) noexcept {
    constexpr StringView Keys[] = {"command", "cmd"};
    return FirstText(input, Keys);
}

Result<void> AgentChatReadToolInput(JsonValue input, AgentChatTool& tool) noexcept {
    if (!input.IsObject() || input.Size() == 0) {
        return Result<void>::Success();
    }

    String shown(tool.input.GetAllocator());
    auto read = AgentChatWriteShown(input, shown);
    if (read) {
        read = tool.SetInput(shown.View());
    }

    return read ? tool.subject.TryAssign(
                      SubjectOf(input, tool).TrimAscii().LeftBytesAtCodePoint(SubjectBytes))
                : Move(read);
}

Result<void> AgentChatReadToolOutput(JsonValue content, AgentChatTool& tool) noexcept {
    if (!content.IsArray()) {
        String shown(tool.output.GetAllocator());
        auto read = AgentChatWriteShown(content, shown);
        return read ? tool.SetOutput(shown.View()) : Move(read);
    }

    StringBuilder<1024> all(tool.output.GetAllocator());
    for (usize index = 0; index < content.Size(); ++index) {
        // ACP는 글 블록을 {type:"content", content:{…}}로 한 번 더 싼다.
        const JsonValue block = content.At(index);
        const JsonValue inner = block.Find("content");
        const StringView text = AgentChatTextOf((inner.IsObject() ? inner : block).Find("text"));
        if (!text.IsEmpty()) {
            all.Append(all.IsEmpty() ? StringView() : StringView("\n")).Append(text);
        }
    }

    auto status = all.Status();
    return status ? tool.SetOutput(all.View()) : Move(status);
}

} // namespace rocks::editor
