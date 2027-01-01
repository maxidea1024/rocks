#include "AgentChatFilePolicy.h"

#include "AgentChatPath.h"

namespace rocks::editor {

namespace {

constexpr StringView TextExtensions[] = {".spark", ".hlsl", ".hlsli", ".md",
                                         ".txt",    ".csv",  ".json",  ".json5"};
constexpr StringView ClosedFolders[] = {"Saved", "Config", "Plugins", "node_modules"};

bool IsOpenPart(StringView part) noexcept {
    // 점으로 시작하는 폴더와 파일은 저장소와 도구의 설정이다. 끝의 점과 빈칸, 콜론은 Windows가
    // 다른 이름으로 읽는다.
    if (part.IsEmpty() || part.StartsWith(".") || part.EndsWith(".") || part.EndsWith(" ") ||
        part.Contains(":")) {
        return false;
    }

    for (const StringView folder : ClosedFolders) {
        if (part.ByteCount() == folder.ByteCount() && part.StartsWith(folder)) {
            return false;
        }
    }

    return true;
}

} // namespace

bool AgentChatMayEditFile(StringView path, StringView project) noexcept {
    if (!IsAgentPathInside(path, project)) {
        return false;
    }

    usize begin = project.ByteCount();
    if (IsAgentPathSeparator(path.Data()[begin])) {
        ++begin;
    }

    for (usize index = begin; index <= path.ByteCount(); ++index) {
        if (index == path.ByteCount() || IsAgentPathSeparator(path.Data()[index])) {
            if (!IsOpenPart(path.SliceBytes(begin, index - begin))) {
                return false;
            }

            begin = index + 1;
        }
    }

    for (const StringView extension : TextExtensions) {
        if (path.EndsWith(extension)) {
            return true;
        }
    }

    return false;
}

} // namespace rocks::editor
