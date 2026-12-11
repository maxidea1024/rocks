#include "RecentProjects.h"

#include <EditorFramework/EditorFrameworkLog.h>

#include <AssetDatabase/AtomicFileWrite.h>
#include <Core/Diagnostics/Log.h>
#include <Core/FileRead.h>
#include <Core/Text/Json.h>
#include <Core/Text/Path.h>
#include <Core/Text/StringBuilder.h>
#include <Platform/File.h>
#include <Projects/ProjectLocation.h>

namespace rocks::editor {

namespace {

// 파일 키다(30.4절 8 ST7c1).
constexpr StringView RecentVersionKey = "version";
constexpr StringView RecentProjectsKey = "projects";
constexpr StringView RecentPathKey = "path";
constexpr StringView RecentOpenedUtcKey = "openedUtc";

char RecentAsciiLower(char byte) noexcept {
    return byte >= 'A' && byte <= 'Z' ? static_cast<char>(byte - 'A' + 'a') : byte;
}

// directory/name 경로를 만든다.
Result<void> MakeRecentFilePath(StringView directory, StringView name,
                                StringBuilder<>& out) noexcept {
    out.Clear();
    Result<void> built = out.TryAppend(directory);
    if (built) {
        built = out.TryAppend("/");
    }

    if (built) {
        built = out.TryAppend(name);
    }

    return built;
}

} // namespace

RecentProjects::RecentProjects(Allocator& allocator) noexcept
    : allocator_(allocator), entries_(allocator), directory_(allocator), rejected_(allocator) {
}

bool RecentProjects::IsSamePath(StringView left, StringView right) noexcept {
    if (left.ByteCount() != right.ByteCount()) {
        return false;
    }

    // 드라이브 문자("C:")만 대소문자를 무시한다(Path::IsUnder와 같은 규칙).
    const usize count = left.ByteCount();
    const bool drive = count >= 2 && left.Data()[1] == ':' && right.Data()[1] == ':';
    for (usize index = 0; index < count; ++index) {
        const char a = left.Data()[index];
        const char b = right.Data()[index];
        if (a == b) {
            continue;
        }

        if (!(drive && index == 0 && RecentAsciiLower(a) == RecentAsciiLower(b))) {
            return false;
        }
    }

    return true;
}

bool RecentProjects::IsStorablePath(StringView path) noexcept {
    if (path.IsEmpty()) {
        return false;
    }

    for (usize index = 0; index < path.ByteCount(); ++index) {
        if (path.Data()[index] == '\0') {
            return false;
        }
    }

    auto root = Path::Root(path);
    if (!root) {
        return false;
    }

    switch (root.Value()) {
    case PathRoot::PosixRoot:
    case PathRoot::WindowsDriveAbsolute:
    case PathRoot::WindowsUnc:
        return true;
    default:
        return false;
    }
}

StringView RecentProjects::NameOf(StringView path) noexcept {
    const usize slash =
        path.Find("/", StringComparison::CaseSensitive, StringSearchDirection::FromEnd);
    StringView name = slash == StringView::NotFound
                          ? path
                          : path.SliceBytes(slash + 1, path.ByteCount() - slash - 1);
    if (name.EndsWith(ProjectDescriptorExtension, StringComparison::CaseSensitive)) {
        name = name.SliceBytes(0, name.ByteCount() - ProjectDescriptorExtension.ByteCount());
    }

    return name;
}

usize RecentProjects::Find(StringView path) const noexcept {
    for (usize index = 0; index < entries_.Size(); ++index) {
        if (IsSamePath(entries_[index].path.View(), path)) {
            return index;
        }
    }

    return entries_.Size();
}

Result<RecentProjectsLoadState> RecentProjects::Load(StringView directory) noexcept {
    if (directory.IsEmpty()) {
        return Result<RecentProjectsLoadState>::Failure(ErrorCode::InvalidArgument);
    }

    if (auto assigned = directory_.TryAssign(directory); !assigned) {
        return Result<RecentProjectsLoadState>::Failure(assigned.Error());
    }

    entries_.Clear();
    rejected_.Clear();
    hasRejected_ = false;
    unreadable_ = false;
    unreadableReported_ = false;
    loaded_ = true;
    ++generation_;
    StringBuilder<> path(allocator_);
    if (auto made = MakeRecentFilePath(directory_.View(), RecentProjectsFileName, path); !made) {
        return Result<RecentProjectsLoadState>::Failure(made.Error());
    }

    Array<uint8> bytes(allocator_);
    bool existed = false;
    auto read = ReadWholeFile(platform::PhysicalFileSystem(), path.View(),
                              MaxRecentProjectsFileBytes, bytes, existed);
    if (!read) {
        if (read.Error() == ErrorCode::OutOfMemory) {
            return Result<RecentProjectsLoadState>::Failure(read.Error());
        }

        // 읽지 못한 파일은 덮어쓰지 않는다(배치 파일과 같다 — 사용자의 목록을 잃지 않는다).
        unreadable_ = true;
        Log::Error(LogEditorFramework,
                   "The recent project list '{Path}' could not be read ({Error}); starting with "
                   "an empty list and not saving over that file",
                   path.View(), ErrorCodeName(read.Error()));
        return Result<RecentProjectsLoadState>::Success(RecentProjectsLoadState::Unreadable);
    }

    if (!existed) {
        return Result<RecentProjectsLoadState>::Success(RecentProjectsLoadState::Missing);
    }

    RecentProjectsLoadState state = RecentProjectsLoadState::Loaded;
    const StringView text(reinterpret_cast<const char*>(bytes.Data()), bytes.Size());
    if (auto parsed = Parse(text, state); !parsed) {
        return Result<RecentProjectsLoadState>::Failure(parsed.Error());
    }

    if (state == RecentProjectsLoadState::Rejected) {
        entries_.Clear();
        rejected_ = Move(bytes);
        hasRejected_ = true;
        Log::Warning(LogEditorFramework,
                     "The recent project list '{Path}' was rejected; starting with an empty list. "
                     "The rejected file is kept as {File} on the next save",
                     path.View(), RecentProjectsRejectedFileName);
    }

    return Result<RecentProjectsLoadState>::Success(state);
}

Result<void> RecentProjects::Parse(StringView text, RecentProjectsLoadState& state) noexcept {
    JsonDocument document(allocator_);
    const JsonError error = document.Parse(text);
    if (!error.Succeeded()) {
        if (error.code == JsonErrorCode::OutOfMemory) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        Log::Warning(LogEditorFramework,
                     "The recent project list is not valid JSON at line {Line}, column {Column}: "
                     "{Reason}",
                     error.position.line, error.position.column,
                     StringView(JsonErrorMessage(error.code)));
        state = RecentProjectsLoadState::Rejected;
        return Result<void>::Success();
    }

    const JsonValue root = document.Root();
    const JsonValue version = root.IsObject() ? root.Find(RecentVersionKey) : JsonValue();
    const JsonValue projects = root.IsObject() ? root.Find(RecentProjectsKey) : JsonValue();
    auto versionValue = version.IsValid() && version.IsNumber()
                            ? version.TryGetInt64()
                            : Result<int64>::Failure(ErrorCode::InvalidArgument);
    if (!root.IsObject() || !versionValue || versionValue.Value() != RecentProjectsVersion ||
        !projects.IsValid() || !projects.IsArray()) {
        Log::Warning(LogEditorFramework,
                     "The recent project list needs an object with \"version\": {Version} and a "
                     "\"projects\" array",
                     RecentProjectsVersion);
        state = RecentProjectsLoadState::Rejected;
        return Result<void>::Success();
    }

    for (usize index = 0; index < root.Size(); ++index) {
        const StringView key = root.KeyAt(index);
        if (key != RecentVersionKey && key != RecentProjectsKey) {
            Log::Warning(LogEditorFramework,
                         "The recent project list has an unknown key '{Key}'; it is ignored", key);
        }
    }

    for (usize index = 0; index < projects.Size(); ++index) {
        const JsonValue item = projects.At(index);
        const JsonValue path = item.IsObject() ? item.Find(RecentPathKey) : JsonValue();
        const JsonValue opened = item.IsObject() ? item.Find(RecentOpenedUtcKey) : JsonValue();
        if (!path.IsValid() || !path.IsString() || !opened.IsValid() || !opened.IsString()) {
            Log::Warning(LogEditorFramework,
                         "Recent project entry {Index} needs \"path\" and \"openedUtc\" strings; "
                         "it is ignored",
                         index);
            continue;
        }

        for (usize member = 0; member < item.Size(); ++member) {
            const StringView key = item.KeyAt(member);
            if (key != RecentPathKey && key != RecentOpenedUtcKey) {
                Log::Warning(LogEditorFramework,
                             "Recent project entry {Index} has an unknown key '{Key}'; it is "
                             "ignored",
                             index, key);
            }
        }

        const StringView pathText = path.GetString();
        auto openedUtc = TryParseIso8601(opened.GetString());
        if (!IsStorablePath(pathText) || !openedUtc) {
            Log::Warning(LogEditorFramework,
                         "Recent project entry {Index} has a relative or empty path or an invalid "
                         "time ('{Path}', '{Time}'); it is ignored",
                         index, pathText, opened.GetString());
            continue;
        }

        if (Find(pathText) != entries_.Size()) {
            Log::Warning(LogEditorFramework,
                         "Recent project entry {Index} repeats '{Path}'; the later entry is "
                         "ignored",
                         index, pathText);
            continue;
        }

        if (entries_.Size() == MaxRecentProjects) {
            Log::Warning(LogEditorFramework,
                         "The recent project list has more than {Max} entries; the rest are "
                         "ignored",
                         MaxRecentProjects);
            break;
        }

        auto added = entries_.TryEmplaceBack(allocator_);
        if (!added) {
            return Result<void>::Failure(added.Error());
        }

        if (auto assigned = added.Value()->path.TryAssign(pathText); !assigned) {
            return assigned;
        }

        added.Value()->openedUtc = openedUtc.Value();
    }

    return Result<void>::Success();
}

Result<void> RecentProjects::Add(StringView path, DateTime openedUtc) noexcept {
    if (!IsStorablePath(path)) {
        Log::Warning(LogEditorFramework,
                     "'{Path}' is not added to the recent project list: it is not an absolute path",
                     path);
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    RecentProject entry(allocator_);
    if (auto assigned = entry.path.TryAssign(path); !assigned) {
        return assigned;
    }

    entry.openedUtc = openedUtc;
    // 넣기가 실패해도 목록이 그대로이게 자리를 먼저 확보한다.
    if (auto reserved = entries_.TryReserve(entries_.Size() + 1); !reserved) {
        return reserved;
    }

    if (const usize found = Find(path); found != entries_.Size()) {
        (void)entries_.TryRemoveAt(found);
    }

    if (auto inserted = entries_.TryInsert(Move(entry), 0); !inserted) {
        return inserted;
    }

    while (entries_.Size() > MaxRecentProjects) {
        (void)entries_.TryPopBack();
    }

    ++generation_;
    return Result<void>::Success();
}

bool RecentProjects::Remove(StringView path) noexcept {
    const usize found = Find(path);
    if (found == entries_.Size()) {
        return false;
    }

    (void)entries_.TryRemoveAt(found);
    ++generation_;
    return true;
}

Result<void> RecentProjects::Save() noexcept {
    if (!loaded_) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    if (unreadable_) {
        if (!unreadableReported_) {
            unreadableReported_ = true;
            Log::Error(LogEditorFramework,
                       "The recent project list is not saved: its existing file could not be read");
        }

        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    StringBuilder<> json(allocator_);
    JsonWriter writer(json, {});
    Result<void> written = writer.BeginObject();
    if (written) {
        written = writer.Key(RecentVersionKey);
    }

    if (written) {
        written = writer.Int64(RecentProjectsVersion);
    }

    if (written) {
        written = writer.Key(RecentProjectsKey);
    }

    if (written) {
        written = writer.BeginArray();
    }

    StringBuilder<> time(allocator_);
    for (usize index = 0; written && index < entries_.Size(); ++index) {
        time.Clear();
        written = time.TryAppendFormat("{}", entries_[index].openedUtc);
        if (written) {
            written = writer.BeginObject();
        }

        if (written) {
            written = writer.Key(RecentPathKey);
        }

        if (written) {
            written = writer.String(entries_[index].path.View());
        }

        if (written) {
            written = writer.Key(RecentOpenedUtcKey);
        }

        if (written) {
            written = writer.String(time.View());
        }

        if (written) {
            written = writer.EndObject();
        }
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
        Log::Error(LogEditorFramework, "The recent project list could not be written ({Error})",
                   ErrorCodeName(written.Error()));
        return written;
    }

    auto& files = platform::PhysicalFileSystem();
    if (hasRejected_) {
        auto kept = WriteFileAtomically(files, allocator_, directory_.View(),
                                        RecentProjectsRejectedFileName, rejected_.View());
        if (!kept) {
            Log::Error(LogEditorFramework,
                       "The rejected recent project list could not be kept as '{Directory}/{File}' "
                       "({Error}); the list is not saved",
                       directory_.View(), RecentProjectsRejectedFileName,
                       ErrorCodeName(kept.Error()));
            return Result<void>::Failure(kept.Error());
        }

        Log::Warning(LogEditorFramework,
                     "The rejected recent project list was kept as '{Directory}/{File}'",
                     directory_.View(), RecentProjectsRejectedFileName);
        rejected_.Clear();
        hasRejected_ = false;
    }

    const StringView view = json.View();
    auto saved = WriteFileAtomically(
        files, allocator_, directory_.View(), RecentProjectsFileName,
        Span<const uint8>(reinterpret_cast<const uint8*>(view.Data()), view.ByteCount()));
    if (!saved) {
        Log::Error(LogEditorFramework,
                   "The recent project list '{Directory}/{File}' could not be saved ({Error})",
                   directory_.View(), RecentProjectsFileName, ErrorCodeName(saved.Error()));
        return Result<void>::Failure(saved.Error());
    }

    if (saved.Value().notDurable) {
        Log::Warning(LogEditorFramework,
                     "The recent project list '{Directory}/{File}' was saved but the directory "
                     "sync was not confirmed",
                     directory_.View(), RecentProjectsFileName);
    }

    return Result<void>::Success();
}

} // namespace rocks::editor
