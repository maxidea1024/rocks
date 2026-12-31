#include "AgentChatStore.h"

#include "AgentChatPath.h"
#include "EditorAgentLog.h"

#include <ContentHashing/ContentHasher.h>
#include <Core/Diagnostics/Log.h>
#include <Core/FileError.h>
#include <Core/FileRead.h>
#include <Core/Move.h>
#include <Core/Text/StringBuilder.h>

namespace rocks::editor {

namespace {

constexpr uint64 MaxRecordBytes = uint64{1} << 20;
constexpr uint64 MaxLogBytes = uint64{512} << 20;
constexpr uint64 MaxImageBytes = uint64{32} << 20;
constexpr uint64 MaxWaitingBytes = uint64{512} << 20;
constexpr usize ProjectHashBytes = 16;
constexpr usize MaxProjectNameBytes = 40;

StringView TextOf(const Array<uint8>& bytes) noexcept {
    return StringView(reinterpret_cast<const char*>(bytes.Data()), bytes.Size());
}

// 프로젝트의 폴더 이름이다. 경로마다 다르고 사람이 알아볼 수 있다: Sandbox-1a2b3c4d5e6f7a8b
Result<void> WriteProjectFolder(StringView project, StringBuilderBase& out) noexcept {
    StringBuilder<512> same(out.GetAllocator());
    for (usize index = 0; index < project.ByteCount(); ++index) {
        const char character = project.Data()[index];
        const bool capital = character >= 'A' && character <= 'Z';
        const char low = static_cast<char>(character - 'A' + 'a');
        const char plain = IsAgentPathSeparator(character) ? '/' : capital ? low : character;
        same.Append(StringView(&plain, 1));
    }

    const StringView name = AgentPathName(project).LeftBytesAtCodePoint(MaxProjectNameBytes);
    char hex[ContentHash::HexBytes + 1];
    const StringView path = same.View();
    ContentHasher::Hash(
        Span<const uint8>(reinterpret_cast<const uint8*>(path.Data()), path.ByteCount()))
        .ToHex(hex);
    out.Append(name).Append("-").Append(StringView(hex, ProjectHashBytes));
    return same.HasFailed() ? same.Status() : out.Status();
}

} // namespace

AgentChatStore::AgentChatStore(Allocator& allocator, AgentChatDisk& disk) noexcept
    : allocator_(allocator), disk_(disk), root_(allocator), project_(allocator) {
}

Result<void> AgentChatStore::Open(StringView root, StringView project) noexcept {
    project_.Clear();
    StringBuilder<512> folder(allocator_);
    folder.Append(root).Append("/");
    if (auto named = WriteProjectFolder(project, folder); !named) {
        return named;
    }

    if (auto kept = root_.TryAssign(root); !kept) {
        return kept;
    }

    return project_.TryAssign(folder.View());
}

Result<void> AgentChatStore::PathOf(const AgentChatRecord& record, StringView file,
                                    String& out) const noexcept {
    StringBuilder<512> path(allocator_);
    path.Append(project_.View()).Append("/").Append(record.id.View());
    if (!file.IsEmpty()) {
        path.Append("/").Append(file);
    }

    return path.HasFailed() ? path.Status() : out.TryAssign(path.View());
}

Result<void> AgentChatStore::ReadText(StringView path, uint64 limit, Array<uint8>& out) noexcept {
    bool existed = false;
    auto read = ReadWholeFile(disk_.Files(), path, limit, out, existed);
    return read && !existed ? Result<void>::Failure(ErrorCode::NotFound) : Move(read);
}

Result<void> AgentChatStore::List(Array<AgentChatRecord>& out) noexcept {
    if (!IsOpen()) {
        return Result<void>::Success();
    }

    Array<String> folders(allocator_);
    bool exists = false;
    if (auto listed = ListDirectoryFolders(disk_.Files(), project_.View(), folders, exists);
        !listed || !exists) {
        return listed;
    }

    for (const String& folder : folders) {
        if (!IsAgentChatId(folder.View())) {
            continue;
        }

        AgentChatRecord record(allocator_);
        Result<void> read = record.id.TryAssign(folder.View());
        if (read) {
            read = Read(record);
        }

        if (read) {
            read = out.TryPushBack(Move(record));
        }

        if (!read && read.Error() == ErrorCode::OutOfMemory) {
            return read;
        }

        if (!read) {
            Log::Warning(LogEditorAgent, "The chat {Chat} could not be read ({Error})",
                         folder.View(), ErrorCodeName(read.Error()));
        }
    }

    return Result<void>::Success();
}

Result<void> AgentChatStore::Read(AgentChatRecord& record) noexcept {
    if (!IsOpen()) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    AgentChatRecord fresh(allocator_);
    String path(allocator_);
    Array<uint8> bytes(allocator_);
    Result<void> read = fresh.id.TryAssign(record.id.View());
    if (read) {
        read = PathOf(record, "chat.json", path);
    }

    if (read) {
        read = ReadText(path.View(), MaxRecordBytes, bytes);
    }

    if (read) {
        read = ReadAgentChatRecord(TextOf(bytes), fresh);
    }

    if (read) {
        record = Move(fresh);
    }

    return read;
}

Result<void> AgentChatStore::ReadLog(const AgentChatRecord& record, AgentChatLog& out) noexcept {
    if (!IsOpen()) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    String path(allocator_);
    Array<uint8> bytes(allocator_);
    Result<void> read = PathOf(record, "log.jsonl", path);
    if (read) {
        read = ReadText(path.View(), MaxLogBytes, bytes);
    }

    if (read) {
        read = ReadAgentChatLog(TextOf(bytes), out);
    }

    return read;
}

Result<void> AgentChatStore::Lock(const AgentChatRecord& record,
                                  platform::FileLock& lock) noexcept {
    if (!IsOpen() || lock.IsHeld()) {
        return Result<void>::Success();
    }

    String folder(allocator_);
    String path(allocator_);
    if (auto made = PathOf(record, {}, folder); !made) {
        return made;
    }

    if (auto made = PathOf(record, "lock", path); !made) {
        return made;
    }

    platform::FileStatus status =
        platform::MakeDirectoryTree(disk_.Files(), folder.View().Data(), folder.View().ByteCount());
    if (status) {
        status = lock.Acquire(path.View().Data(), path.View().ByteCount(), 0);
    }

    return status ? Result<void>::Success() : Result<void>::Failure(FileErrorCode(status));
}

void AgentChatStore::SaveRecord(const AgentChatRecord& record) noexcept {
    String path(allocator_);
    StringBuilder<1024> text(allocator_);
    if (IsOpen() && WriteAgentChatRecord(record, text) && PathOf(record, "chat.json", path)) {
        disk_.Replace(path.View(), text.View());
    }
}

void AgentChatStore::Flush() noexcept {
    disk_.Flush();
}

void AgentChatStore::AppendLog(const AgentChatRecord& record, StringView lines) noexcept {
    String path(allocator_);
    if (IsOpen() && PathOf(record, "log.jsonl", path)) {
        disk_.Append(path.View(), lines);
    }
}

Result<void> AgentChatStore::ReadWaiting(const AgentChatRecord& record,
                                         Array<AgentChatWaiting>& out) noexcept {
    String path(allocator_);
    Array<uint8> bytes(allocator_);
    if (!IsOpen()) {
        return Result<void>::Success();
    }

    Result<void> read = PathOf(record, "waiting.json", path);
    if (read) {
        read = ReadText(path.View(), MaxWaitingBytes, bytes);
    }

    if (!read) {
        return read.Error() == ErrorCode::NotFound ? Result<void>::Success() : Move(read);
    }

    return ReadAgentChatWaiting(TextOf(bytes), out);
}

void AgentChatStore::SaveWaiting(const AgentChatRecord& record,
                                 Span<const AgentChatWaiting> waiting) noexcept {
    String path(allocator_);
    StringBuilder<1024> text(allocator_);
    if (IsOpen() && WriteAgentChatWaiting(waiting, text) && PathOf(record, "waiting.json", path)) {
        disk_.Replace(path.View(), text.View());
    }
}

Result<void> AgentChatStore::PictureOf(const AgentChatRecord& record, uint64 entry, usize index,
                                       String& out) const noexcept {
    if (!IsOpen()) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    StringBuilder<64> name(allocator_);
    name.AppendFormat("images/{}-{}.png", entry, index);
    return PathOf(record, name.View(), out);
}

uint64 AgentChatStore::SavePicture(const AgentChatRecord& record, uint64 entry, usize index,
                                   Span<const uint8> png) noexcept {
    String path(allocator_);
    return PictureOf(record, entry, index, path) ? disk_.Replace(path.View(), png) : 0;
}

Optional<bool> AgentChatStore::IsPictureSaved(const AgentChatRecord& record, uint64 entry,
                                              usize index, uint64 ticket,
                                              usize byteCount) noexcept {
    if (!disk_.IsDone(ticket)) {
        return {};
    }

    String path(allocator_);
    platform::File file;
    uint64 size = 0;
    const bool isThere = PictureOf(record, entry, index, path) &&
                         file.Open(disk_.Files(), path.View().Data(), path.View().ByteCount(),
                                   platform::FileOpenMode::ReadExisting) &&
                         file.Size(size) && size == byteCount;
    if (file.IsOpen()) {
        static_cast<void>(file.Close());
    }

    return isThere;
}

Result<void> AgentChatStore::ReadPicture(const AgentChatRecord& record, uint64 entry, usize index,
                                         Array<uint8>& out) noexcept {
    String path(allocator_);
    const auto named = PictureOf(record, entry, index, path);
    return named ? ReadText(path.View(), MaxImageBytes, out) : Result<void>::Failure(named.Error());
}

void AgentChatStore::Remove(const AgentChatRecord& record) noexcept {
    String path(allocator_);
    // 폴더 이름이 틀리면 다른 것을 지울 수 있으므로 다시 본다.
    if (IsOpen() && IsAgentChatId(record.id.View()) && PathOf(record, {}, path)) {
        disk_.RemoveFolder(path.View());
    }
}

Result<void> AgentChatStore::ReadOptions(Array<AgentChatKnownOptions>& out) noexcept {
    StringBuilder<512> path(allocator_);
    path.Append(root_.View()).Append("/options.json");
    Array<uint8> bytes(allocator_);
    if (!IsOpen()) {
        return Result<void>::Success();
    }

    auto read = ReadText(path.View(), MaxRecordBytes, bytes);
    if (!read) {
        return read.Error() == ErrorCode::NotFound ? Result<void>::Success() : Move(read);
    }

    return ReadAgentChatOptions(TextOf(bytes), out);
}

void AgentChatStore::SaveOptions(Span<const AgentChatKnownOptions> agents) noexcept {
    StringBuilder<512> path(allocator_);
    path.Append(root_.View()).Append("/options.json");
    StringBuilder<2048> text(allocator_);
    if (IsOpen() && WriteAgentChatOptions(agents, text) && !path.HasFailed()) {
        disk_.Replace(path.View(), text.View());
    }
}

} // namespace rocks::editor
