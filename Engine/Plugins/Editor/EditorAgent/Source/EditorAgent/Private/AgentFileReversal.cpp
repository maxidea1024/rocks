#include "AgentFileReversal.h"

#include "AgentChatPath.h"

#include <Core/AtomicFileWrite.h>
#include <Core/Containers/Array.h>
#include <Core/FileError.h>
#include <Core/FileRead.h>
#include <Core/Text/StringBuilder.h>

namespace rocks::editor {

namespace {

constexpr StringView ByteOrderMark = "\xEF\xBB\xBF";
// 에이전트가 쓴 뒤 커졌으면 어차피 다른 내용이다.
constexpr uint64 MaxReadBytes = uint64{4} << 20;

StringView WithoutMark(StringView text) noexcept {
    return text.StartsWith(ByteOrderMark)
               ? text.SliceBytes(ByteOrderMark.ByteCount(),
                                 text.ByteCount() - ByteOrderMark.ByteCount())
               : text;
}

// CRLF와 LF, BOM이 있고 없음을 같다고 본다.
bool IsSameText(StringView left, StringView right) noexcept {
    left = WithoutMark(left);
    right = WithoutMark(right);
    const char* const leftEnd = left.Data() + left.ByteCount();
    const char* const rightEnd = right.Data() + right.ByteCount();
    const char* a = left.Data();
    const char* b = right.Data();
    while (true) {
        a += a + 1 < leftEnd && a[0] == '\r' && a[1] == '\n' ? 1 : 0;
        b += b + 1 < rightEnd && b[0] == '\r' && b[1] == '\n' ? 1 : 0;
        if (a == leftEnd || b == rightEnd) {
            return a == leftEnd && b == rightEnd;
        }

        if (*a++ != *b++) {
            return false;
        }
    }
}

struct Current {
    explicit Current(Allocator& allocator) noexcept : bytes(allocator), path(allocator) {
    }

    StringView Text() const noexcept {
        return StringView(reinterpret_cast<const char*>(bytes.Data()), bytes.Size());
    }

    Array<uint8> bytes;
    StringBuilder<512> path;
    bool exists = false;
};

// 실제 경로를 만들고 디스크의 내용과 견준다.
AgentFileState Read(platform::FileSystem& files, const AgentChatFileChange& change,
                    StringView project, Current& out) noexcept {
    if (!change.whole) {
        return AgentFileState::NotKept;
    }

    const StringView path = change.path.View();
    if (!IsAgentPathAbsolute(path)) {
        out.path.Append(project).Append("/");
    }

    out.path.Append(path);
    if (out.path.HasFailed()) {
        return AgentFileState::Unreadable;
    }

    if (project.IsEmpty() || path.IsEmpty() || path.Contains("..") ||
        !IsAgentPathInside(out.path.View(), project)) {
        return AgentFileState::Outside;
    }

    if (auto read = ReadWholeFile(files, out.path.View(), MaxReadBytes, out.bytes, out.exists);
        !read) {
        return read.Error() == ErrorCode::CapacityExceeded ? AgentFileState::Changed
                                                           : AgentFileState::Unreadable;
    }

    if (!out.exists) {
        return change.created ? AgentFileState::Reverted : AgentFileState::Changed;
    }

    if (IsSameText(out.Text(), change.after.View())) {
        return AgentFileState::Applied;
    }

    return !change.created && IsSameText(out.Text(), change.before.View())
               ? AgentFileState::Reverted
               : AgentFileState::Changed;
}

// text를 current와 같은 모양으로 쓴다.
void Write(StringView text, StringView current, StringBuilderBase& out) noexcept {
    if (current.StartsWith(ByteOrderMark) && !text.StartsWith(ByteOrderMark)) {
        out.Append(ByteOrderMark);
    }

    const usize line = current.Find("\n");
    const bool returns = line != IndexNone && line > 0 && current.Data()[line - 1] == '\r';
    if (!returns || text.Contains("\r\n")) {
        out.Append(text);
        return;
    }

    usize start = 0;
    for (usize index = 0; index < text.ByteCount(); ++index) {
        if (text.Data()[index] == '\n') {
            out.Append(text.SliceBytes(start, index - start)).Append("\r\n");
            start = index + 1;
        }
    }

    out.Append(text.SliceBytes(start, text.ByteCount() - start));
}

} // namespace

AgentFileState ReadAgentFileState(platform::FileSystem& files, Allocator& allocator,
                                  const AgentChatFileChange& change, StringView project) noexcept {
    Current current(allocator);
    return Read(files, change, project, current);
}

Result<AgentFileState> RevertAgentFile(platform::FileSystem& files, Allocator& allocator,
                                       const AgentChatFileChange& change, StringView project,
                                       bool reapplies) noexcept {
    using Outcome = Result<AgentFileState>;
    Current current(allocator);
    const AgentFileState state = Read(files, change, project, current);
    if (state != (reapplies ? AgentFileState::Reverted : AgentFileState::Applied)) {
        return Outcome::Success(state);
    }

    const AgentFileState done = reapplies ? AgentFileState::Applied : AgentFileState::Reverted;
    const StringView path = current.path.View();
    if (change.created && !reapplies) {
        const platform::FileStatus removed = files.Delete(path.Data(), path.ByteCount());
        return removed ? Outcome::Success(done) : Outcome::Failure(FileErrorCode(removed));
    }

    StringBuilder<4096> text(allocator);
    Write(reapplies ? change.after.View() : change.before.View(), current.Text(), text);
    if (text.HasFailed()) {
        return Outcome::Failure(ErrorCode::OutOfMemory);
    }

    const StringView bytes = text.View();
    auto written = WriteFileAtomically(
        files, allocator, AgentPathFolder(path), AgentPathName(path),
        Span<const uint8>(reinterpret_cast<const uint8*>(bytes.Data()), bytes.ByteCount()));
    return written ? Outcome::Success(done) : Outcome::Failure(written.Error());
}

} // namespace rocks::editor
