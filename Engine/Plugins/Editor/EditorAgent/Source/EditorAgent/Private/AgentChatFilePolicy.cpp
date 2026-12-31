#include "AgentChatFilePolicy.h"

namespace rocks::editor {

namespace {

constexpr StringView TextExtensions[] = {".spark", ".hlsl", ".hlsli", ".md",
                                         ".txt",    ".csv",  ".json",  ".json5"};
constexpr StringView ClosedFolders[] = {"Saved", "Config", "Plugins", "node_modules"};

bool IsSeparator(char character) noexcept {
    return character == '/' || character == '\\';
}

bool SamePathPrefix(StringView path, StringView prefix) noexcept {
    if (path.ByteCount() <= prefix.ByteCount() || prefix.IsEmpty()) {
        return false;
    }

    for (usize index = 0; index < prefix.ByteCount(); ++index) {
        const StringView left = path.SliceBytes(index, 1);
        const StringView right = prefix.SliceBytes(index, 1);
        const bool same = IsSeparator(left.Data()[0]) ? IsSeparator(right.Data()[0])
                                                      : left.StartsWith(right);
        if (!same) {
            return false;
        }
    }

    return IsSeparator(prefix.Data()[prefix.ByteCount() - 1]) ||
           IsSeparator(path.Data()[prefix.ByteCount()]);
}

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
    if (!SamePathPrefix(path, project)) {
        return false;
    }

    usize begin = project.ByteCount();
    if (IsSeparator(path.Data()[begin])) {
        ++begin;
    }

    for (usize index = begin; index <= path.ByteCount(); ++index) {
        if (index == path.ByteCount() || IsSeparator(path.Data()[index])) {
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
