#include "ProjectsAllocator.h"

#include <Projects/AutoLoadProject.h>

#include <Core/AtomicFileWrite.h>
#include <Core/Containers/Array.h>
#include <Core/FileError.h>
#include <Core/FileRead.h>
#include <Platform/File.h>
#include <Platform/Path.h>

namespace rocks {

namespace {

// 사용자 폴더 경로의 byte 상한이다.
constexpr usize UserDataPathBytes = 4096;

// 파일에 한 줄로 쓰고 다시 읽을 수 있는 경로인지다.
bool IsAutoLoadLine(StringView text) noexcept {
    if (!text.IsValidUtf8() || text.ByteCount() > MaxAutoLoadProjectFileBytes) {
        return false;
    }

    for (usize index = 0; index < text.ByteCount(); ++index) {
        const char byte = text.Data()[index];
        if (byte == '\0' || byte == '\r' || byte == '\n') {
            return false;
        }
    }

    return true;
}

// 끝의 줄바꿈을 뺀다.
StringView TrimAutoLoadLineEnd(StringView text) noexcept {
    usize count = text.ByteCount();
    while (count > 0 && (text.Data()[count - 1] == '\n' || text.Data()[count - 1] == '\r')) {
        --count;
    }

    return StringView(text.Data(), count);
}

Result<void> ReplaceAutoLoadFile(StringView file, StringView text) noexcept {
    StringView directory;
    StringView name;
    if (!file.Split("/", directory, name, StringComparison::CaseSensitive,
                    StringSearchDirection::FromEnd)) {
        directory = ".";
        name = file;
    }

    auto written = WriteFileAtomically(
        platform::PhysicalFileSystem(), detail::ProjectsAllocator(), directory, name,
        Span<const uint8>(reinterpret_cast<const uint8*>(text.Data()), text.ByteCount()));
    return written ? Result<void>::Success() : Result<void>::Failure(written.Error());
}

Result<void> DeleteAutoLoadFile(StringView file) noexcept {
    const platform::FileStatus deleted =
        platform::PhysicalFileSystem().Delete(file.Data(), file.ByteCount());
    if (!deleted && deleted.code != platform::FileCode::NotFound) {
        return Result<void>::Failure(FileErrorCode(deleted));
    }

    return Result<void>::Success();
}

Result<void> MakeInProgressPath(StringView file, String& out) noexcept {
    if (file.IsEmpty()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (auto assigned = out.TryAssign(file); !assigned) {
        return assigned;
    }

    return out.TryAppend(AutoLoadInProgressSuffix);
}

} // namespace

Result<void> MakeUserDataPath(StringView relative, String& out) noexcept {
    out.Clear();
    if (relative.IsEmpty()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    char folder[UserDataPathBytes];
    usize length = 0;
    if (const platform::FileStatus found = platform::GetStandardDirectory(
            platform::StandardDirectory::UserData, folder, sizeof(folder), length);
        !found) {
        return Result<void>::Failure(FileErrorCode(found));
    }

    Result<void> made = out.TryAppend(StringView(folder, length));
    if (made) {
        // 루트만 '/'로 끝난다(GetStandardDirectory 계약). 그 밖은 구분자를 잇는다.
        auto replaced = out.TryReplace("\\", "/", StringComparison::CaseSensitive);
        made = replaced ? Result<void>::Success() : Result<void>::Failure(replaced.Error());
    }

    if (made && !out.View().EndsWith("/", StringComparison::CaseSensitive)) {
        made = out.TryAppend("/");
    }

    if (made) {
        made = out.TryAppend(relative);
    }

    if (!made) {
        out.Clear();
    }

    return made;
}

Result<bool> ReadAutoLoadProject(StringView file, String& project) noexcept {
    project.Clear();
    if (file.IsEmpty()) {
        return Result<bool>::Failure(ErrorCode::InvalidArgument);
    }

    Array<uint8> bytes(detail::ProjectsAllocator());
    bool existed = false;
    if (auto read = ReadWholeFile(platform::PhysicalFileSystem(), file, MaxAutoLoadProjectFileBytes,
                                  bytes, existed);
        !read) {
        return Result<bool>::Failure(read.Error());
    }

    if (!existed) {
        return Result<bool>::Success(false);
    }

    const StringView line =
        TrimAutoLoadLineEnd(StringView(reinterpret_cast<const char*>(bytes.Data()), bytes.Size()));
    if (!IsAutoLoadLine(line)) {
        return Result<bool>::Failure(ErrorCode::CorruptData);
    }

    if (auto assigned = project.TryAssign(line); !assigned) {
        return Result<bool>::Failure(assigned.Error());
    }

    return Result<bool>::Success(true);
}

Result<void> WriteAutoLoadProject(StringView file, StringView project) noexcept {
    if (file.IsEmpty() || !IsAutoLoadLine(project)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    return ReplaceAutoLoadFile(file, project);
}

Result<void> RemoveAutoLoadProject(StringView file) noexcept {
    if (file.IsEmpty()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    return DeleteAutoLoadFile(file);
}

Result<bool> HasAutoLoadInProgress(StringView file) noexcept {
    String path(detail::ProjectsAllocator());
    if (auto made = MakeInProgressPath(file, path); !made) {
        return Result<bool>::Failure(made.Error());
    }

    bool exists = false;
    if (const platform::FileStatus checked = platform::PhysicalFileSystem().FileExists(
            path.View().Data(), path.View().ByteCount(), exists);
        !checked) {
        return Result<bool>::Failure(FileErrorCode(checked));
    }

    return Result<bool>::Success(exists);
}

Result<void> WriteAutoLoadInProgress(StringView file) noexcept {
    String path(detail::ProjectsAllocator());
    if (auto made = MakeInProgressPath(file, path); !made) {
        return made;
    }

    return ReplaceAutoLoadFile(path.View(), StringView());
}

Result<void> RemoveAutoLoadInProgress(StringView file) noexcept {
    String path(detail::ProjectsAllocator());
    if (auto made = MakeInProgressPath(file, path); !made) {
        return made;
    }

    return DeleteAutoLoadFile(path.View());
}

} // namespace rocks
