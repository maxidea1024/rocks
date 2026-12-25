#include "ConsoleHistory.h"

#include <EditorFramework/EditorFrameworkLog.h>

#include <Core/AtomicFileWrite.h>
#include <Core/Diagnostics/Log.h>
#include <Core/FileRead.h>
#include <Core/Text/Json.h>
#include <Core/Text/StringBuilder.h>
#include <Platform/File.h>

namespace rocks::editor {

namespace {

constexpr StringView HistoryVersionKey = "version";
constexpr StringView HistoryLinesKey = "lines";

Result<void> MakeHistoryPath(StringView directory, StringBuilder<>& out) noexcept {
    Result<void> built = out.TryAppend(directory);
    if (built) {
        built = out.TryAppend("/");
    }

    if (built) {
        built = out.TryAppend(ConsoleHistoryFileName);
    }

    return built;
}

} // namespace

ConsoleHistory::ConsoleHistory(Allocator& allocator) noexcept
    : allocator_(allocator), lines_(allocator), directory_(allocator), rejected_(allocator) {
}

Result<void> ConsoleHistory::Load(StringView directory) noexcept {
    if (directory.IsEmpty()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    lines_.Clear();
    rejected_.Clear();
    hasRejected_ = false;
    unreadable_ = false;
    Result<void> read = directory_.TryAssign(directory);
    if (read) {
        read = Read();
    }

    if (!read) {
        // 읽다 만 이력으로 파일을 덮어쓰지 않는다.
        lines_.Clear();
        directory_.Clear();
    }

    return read;
}

Result<void> ConsoleHistory::Read() noexcept {
    StringBuilder<> path(allocator_);
    if (auto made = MakeHistoryPath(directory_.View(), path); !made) {
        return made;
    }

    Array<uint8> bytes(allocator_);
    bool existed = false;
    auto read = ReadWholeFile(platform::PhysicalFileSystem(), path.View(),
                              MaxConsoleHistoryFileBytes, bytes, existed);
    if (!read) {
        if (read.Error() == ErrorCode::OutOfMemory) {
            return read;
        }

        unreadable_ = true;
        Log::Warning(LogEditorFramework,
                     "The console history '{Path}' could not be read ({Error}); this run starts "
                     "with an empty history and does not save over that file",
                     path.View(), ErrorCodeName(read.Error()));
        return Result<void>::Success();
    }

    if (!existed) {
        return Result<void>::Success();
    }

    bool rejected = false;
    auto parsed =
        Parse(StringView(reinterpret_cast<const char*>(bytes.Data()), bytes.Size()), rejected);
    if (parsed && rejected) {
        rejected_ = Move(bytes);
        hasRejected_ = true;
        Log::Warning(LogEditorFramework,
                     "The console history '{Path}' was rejected; it needs an object with "
                     "\"version\": {Version} and a \"lines\" array. It starts empty and the "
                     "rejected file is kept as {File} on the next save",
                     path.View(), ConsoleHistoryVersion, ConsoleHistoryRejectedFileName);
    }

    return parsed;
}

Result<void> ConsoleHistory::Parse(StringView text, bool& rejected) noexcept {
    JsonDocument document(allocator_);
    const JsonError error = document.Parse(text);
    if (error.code == JsonErrorCode::OutOfMemory) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    const JsonValue root = error.Succeeded() ? document.Root() : JsonValue();
    const bool isObject = root.IsValid() && root.IsObject();
    const JsonValue version = isObject ? root.Find(HistoryVersionKey) : JsonValue();
    const JsonValue lines = isObject ? root.Find(HistoryLinesKey) : JsonValue();
    auto number = version.IsValid() && version.IsNumber()
                      ? version.TryGetInt64()
                      : Result<int64>::Failure(ErrorCode::InvalidArgument);
    if (!number || number.Value() != ConsoleHistoryVersion || !lines.IsValid() ||
        !lines.IsArray()) {
        rejected = true;
        return Result<void>::Success();
    }

    for (usize index = 0; index < lines.Size(); ++index) {
        const JsonValue line = lines.At(index);
        if (!line.IsString() || line.GetString().TrimAscii().IsEmpty()) {
            Log::Warning(LogEditorFramework,
                         "Console history line {Index} is not text; it is ignored", index);
            continue;
        }

        if (auto added = Add(line.GetString()); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

Result<void> ConsoleHistory::Add(StringView line) noexcept {
    line = line.TrimAscii();
    if (line.IsEmpty()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // line은 이력 안의 글자일 수 있다(고른 이력을 다시 실행) — 지우기 전에 복사하고 자리를 잡는다.
    String copy(allocator_);
    Result<void> ready = copy.TryAssign(line);
    if (ready) {
        ready = lines_.TryReserve(lines_.Size() + 1);
    }

    if (!ready) {
        return ready;
    }

    for (usize index = 0; index < lines_.Size(); ++index) {
        if (lines_[index].View() == copy.View()) {
            (void)lines_.TryRemoveAt(index);
            break;
        }
    }

    if (lines_.Size() == MaxConsoleHistoryLines) {
        (void)lines_.TryRemoveAt(0);
    }

    (void)lines_.TryPushBack(Move(copy));
    return Result<void>::Success();
}

Result<void> ConsoleHistory::KeepRejected() noexcept {
    if (!hasRejected_) {
        return Result<void>::Success();
    }

    auto kept = WriteFileAtomically(platform::PhysicalFileSystem(), allocator_, directory_.View(),
                                    ConsoleHistoryRejectedFileName, rejected_.View());
    if (!kept) {
        return Result<void>::Failure(kept.Error());
    }

    rejected_.Clear();
    hasRejected_ = false;
    return Result<void>::Success();
}

Result<void> ConsoleHistory::Save() noexcept {
    if (directory_.IsEmpty()) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    if (unreadable_) {
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    StringBuilder<> path(allocator_);
    if (auto made = MakeHistoryPath(directory_.View(), path); !made) {
        return made;
    }

    StringBuilder<> json(allocator_);
    JsonWriter writer(json, {});
    Result<void> written = writer.BeginObject();
    if (written) {
        written = writer.Key(HistoryVersionKey);
    }

    if (written) {
        written = writer.Int64(ConsoleHistoryVersion);
    }

    if (written) {
        written = writer.Key(HistoryLinesKey);
    }

    if (written) {
        written = writer.BeginArray();
    }

    for (usize index = 0; written && index < lines_.Size(); ++index) {
        written = writer.String(lines_[index].View());
    }

    if (written) {
        written = writer.EndArray();
    }

    if (written) {
        written = writer.EndObject();
    }

    if (written) {
        written = writer.Finish();
    }

    if (!written) {
        return written;
    }

    // 거부한 원본을 남기지 못하면 덮어쓰지 않는다.
    if (auto kept = KeepRejected(); !kept) {
        return kept;
    }

    const StringView view = json.View();
    auto saved = WriteFileAtomically(
        platform::PhysicalFileSystem(), allocator_, directory_.View(), ConsoleHistoryFileName,
        Span<const uint8>(reinterpret_cast<const uint8*>(view.Data()), view.ByteCount()));
    return saved ? Result<void>::Success() : Result<void>::Failure(saved.Error());
}

} // namespace rocks::editor
