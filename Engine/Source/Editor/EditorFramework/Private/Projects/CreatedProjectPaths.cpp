#include "CreatedProjectPaths.h"

#include "RecentProjects.h"

#include <EditorFramework/EditorFrameworkLog.h>

#include <Core/Diagnostics/Log.h>
#include <Core/Text/Json.h>
#include <Core/Text/StringBuilder.h>

namespace rocks::editor {

namespace {

constexpr StringView CreatedVersionKey = "version";
constexpr StringView CreatedPathsKey = "paths";

} // namespace

CreatedProjectPaths::CreatedProjectPaths(Allocator& allocator) noexcept
    : allocator_(allocator), paths_(allocator),
      file_(allocator, {.file = CreatedProjectPathsFileName,
                        .rejected = CreatedProjectPathsRejectedFileName,
                        .label = "created project location list",
                        .maxBytes = MaxCreatedProjectPathsFileBytes}) {
}

usize CreatedProjectPaths::Find(StringView path) const noexcept {
    for (usize index = 0; index < paths_.Size(); ++index) {
        if (RecentProjects::IsSamePath(paths_[index].View(), path)) {
            return index;
        }
    }

    return paths_.Size();
}

Result<UserListState> CreatedProjectPaths::Load(StringView directory) noexcept {
    Array<uint8> bytes(allocator_);
    auto read = file_.Read(directory, bytes);
    if (!read) {
        return read;
    }

    paths_.Clear();
    UserListState state = read.Value();
    if (state != UserListState::Loaded) {
        return read;
    }

    const StringView text(reinterpret_cast<const char*>(bytes.Data()), bytes.Size());
    if (auto parsed = Parse(text, state); !parsed) {
        paths_.Clear();
        return Result<UserListState>::Failure(parsed.Error());
    }

    if (state == UserListState::Rejected) {
        file_.Reject(Move(bytes));
    }

    return Result<UserListState>::Success(state);
}

Result<void> CreatedProjectPaths::Parse(StringView text, UserListState& state) noexcept {
    JsonDocument document(allocator_);
    const JsonError error = document.Parse(text);
    if (error.code == JsonErrorCode::OutOfMemory) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    const JsonValue root = error.Succeeded() ? document.Root() : JsonValue();
    const bool isObject = root.IsValid() && root.IsObject();
    const JsonValue version = isObject ? root.Find(CreatedVersionKey) : JsonValue();
    const JsonValue paths = isObject ? root.Find(CreatedPathsKey) : JsonValue();
    auto versionValue = version.IsValid() && version.IsNumber()
                            ? version.TryGetInt64()
                            : Result<int64>::Failure(ErrorCode::InvalidArgument);
    if (!versionValue || versionValue.Value() != CreatedProjectPathsVersion || !paths.IsValid() ||
        !paths.IsArray()) {
        Log::Warning(
            LogEditorFramework,
            "The created project location list needs an object with \"version\": {Version} "
            "and a \"paths\" array",
            CreatedProjectPathsVersion);
        state = UserListState::Rejected;
        return Result<void>::Success();
    }

    for (usize index = 0; index < paths.Size(); ++index) {
        const JsonValue item = paths.At(index);
        const StringView path = item.IsString() ? item.GetString() : StringView();
        if (!RecentProjects::IsStorablePath(path) || Find(path) != paths_.Size() ||
            paths_.Size() == MaxCreatedProjectPaths) {
            Log::Warning(LogEditorFramework,
                         "Created project location {Index} ('{Path}') is not an absolute path, "
                         "repeats an earlier one or is past the limit of {Max}; it is ignored",
                         index, path, MaxCreatedProjectPaths);
            continue;
        }

        auto added = paths_.TryEmplaceBack(allocator_);
        if (!added) {
            return Result<void>::Failure(added.Error());
        }

        if (auto assigned = added.Value()->TryAssign(path); !assigned) {
            return assigned;
        }
    }

    return Result<void>::Success();
}

Result<void> CreatedProjectPaths::Add(StringView path) noexcept {
    if (!RecentProjects::IsStorablePath(path)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // 목록 안의 글을 받아도 되게 먼저 복사하고, 실패해도 목록이 그대로이게 자리를 먼저 확보한다.
    String entry(allocator_);
    if (auto assigned = entry.TryAssign(path); !assigned) {
        return assigned;
    }

    if (auto reserved = paths_.TryReserve(paths_.Size() + 1); !reserved) {
        return reserved;
    }

    if (const usize found = Find(entry.View()); found != paths_.Size()) {
        (void)paths_.TryRemoveAt(found);
    }

    if (auto inserted = paths_.TryInsert(Move(entry), 0); !inserted) {
        return inserted;
    }

    while (paths_.Size() > MaxCreatedProjectPaths) {
        (void)paths_.TryPopBack();
    }

    return Result<void>::Success();
}

Result<void> CreatedProjectPaths::Save() noexcept {
    if (auto writable = file_.CheckWritable(); !writable) {
        return writable;
    }

    StringBuilder<> json(allocator_);
    JsonWriter writer(json, {});
    Result<void> written = writer.BeginObject();
    if (written) {
        written = writer.Key(CreatedVersionKey);
    }

    if (written) {
        written = writer.Int64(CreatedProjectPathsVersion);
    }

    if (written) {
        written = writer.Key(CreatedPathsKey);
    }

    if (written) {
        written = writer.BeginArray();
    }

    for (usize index = 0; written && index < paths_.Size(); ++index) {
        written = writer.String(paths_[index].View());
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
        Log::Error(LogEditorFramework,
                   "The created project location list could not be written ({Error})",
                   ErrorCodeName(written.Error()));
        return written;
    }

    return file_.Write(json.View());
}

} // namespace rocks::editor
