#include <Base/PlacementNew.h>
#include <Platform/File.h>
#include <Platform/Fatal.h>
#include <Platform/Memory.h>
#include "../Common/FileInternal.h"
#include "FileType.h"
#include "WindowsFileCommon.h"
#include "WindowsPathGuard.h"

#include <Platform/Win64/WindowsHeadersBegin.h>

#include <Windows.h>

#include <Platform/Win64/WindowsHeadersEnd.h>

namespace rocks::platform {
namespace {

using detail::NativeError;
using detail::WidePath;

void ClearFileTypeError() noexcept {
    SetLastError(ERROR_SUCCESS);
}

uint32 ReadFileType(void* handle) noexcept {
    return static_cast<uint32>(GetFileType(handle));
}

uint32 ReadFileTypeError() noexcept {
    return static_cast<uint32>(GetLastError());
}

constexpr detail::FileTypeOperations fileTypeOps{ClearFileTypeError, ReadFileType,
                                                 ReadFileTypeError};
static_assert(FILE_TYPE_UNKNOWN == 0 && ERROR_SUCCESS == 0);

class WindowsFileHandle final : public FileHandle {
public:
    WindowsFileHandle(HANDLE handle, bool writable) noexcept
        : handle_(handle), writable_(writable) {
    }
    FileTransfer Read(void* destination, usize bytes) noexcept override {
        if (bytes == 0) {
            return {{}, 0};
        }
        const DWORD amount = bytes > 0x7ffff000U ? 0x7ffff000U : static_cast<DWORD>(bytes);
        DWORD done = 0;
        if (!ReadFile(handle_, destination, amount, &done, nullptr)) {
            return {NativeError(GetLastError()), done};
        }
        return {{}, done};
    }
    FileTransfer Write(const void* source, usize bytes) noexcept override {
        if (bytes == 0) {
            return {{}, 0};
        }
        const DWORD amount = bytes > 0x7ffff000U ? 0x7ffff000U : static_cast<DWORD>(bytes);
        DWORD done = 0;
        if (!WriteFile(handle_, source, amount, &done, nullptr)) {
            return {NativeError(GetLastError()), done};
        }
        return {{}, done};
    }
    FileStatus Seek(int64 offset, FileSeekOrigin origin, uint64& position) noexcept override {
        DWORD method = FILE_BEGIN;
        if (origin == FileSeekOrigin::Current) {
            method = FILE_CURRENT;
        } else if (origin == FileSeekOrigin::End) {
            method = FILE_END;
        } else if (origin != FileSeekOrigin::Begin) {
            return {FileCode::InvalidArgument, 0};
        }
        LARGE_INTEGER distance{};
        LARGE_INTEGER result{};
        distance.QuadPart = offset;
        if (!SetFilePointerEx(handle_, distance, &result, method)) {
            return NativeError(GetLastError());
        }
        if (result.QuadPart < 0) {
            return {FileCode::SystemError, 0};
        }
        position = static_cast<uint64>(result.QuadPart);
        return {};
    }
    FileStatus Size(uint64& bytes) noexcept override {
        LARGE_INTEGER size{};
        if (!GetFileSizeEx(handle_, &size)) {
            return NativeError(GetLastError());
        }
        if (size.QuadPart < 0) {
            return {FileCode::SystemError, 0};
        }
        bytes = static_cast<uint64>(size.QuadPart);
        return {};
    }
    FileStatus Flush() noexcept override {
        // 쓰기 권한 없는 핸들은 FlushFileBuffers가 ERROR_ACCESS_DENIED다. 이 핸들로 쓴 내용이
        // 없으므로 성공으로 본다(POSIX fsync와 같은 결과).
        if (!writable_) {
            return {};
        }
        if (!FlushFileBuffers(handle_)) {
            return NativeError(GetLastError());
        }
        return {};
    }
    FileStatus Close() noexcept override {
        HANDLE value = handle_;
        handle_ = INVALID_HANDLE_VALUE;
        if (!CloseHandle(value)) {
            return NativeError(GetLastError());
        }
        return {};
    }
    void Destroy() noexcept override {
        this->~WindowsFileHandle();
        AlignedFree(this);
    }

private:
    HANDLE handle_;
    bool writable_;
};

class WindowsFileSystem final : public FileSystem {
public:
    FileStatus Open(const char* path, usize bytes, FileOpenMode mode,
                    FileHandle*& out) noexcept override {
        if (out != nullptr) {
            return {FileCode::InvalidArgument, 0};
        }
        DWORD access = GENERIC_READ;
        DWORD disposition = OPEN_EXISTING;
        switch (mode) {
        case FileOpenMode::ReadExisting:
            break;
        case FileOpenMode::ReadWriteExisting:
            access |= GENERIC_WRITE;
            break;
        case FileOpenMode::CreateNew:
            access |= GENERIC_WRITE;
            disposition = CREATE_NEW;
            break;
        case FileOpenMode::CreateAlways:
            access |= GENERIC_WRITE;
            disposition = CREATE_ALWAYS;
            break;
        case FileOpenMode::Append:
            // FILE_WRITE_DATA 없이 FILE_APPEND_DATA만 있으면 OS가 언제나 끝에 붙인다.
            access = FILE_APPEND_DATA | FILE_READ_ATTRIBUTES | SYNCHRONIZE;
            disposition = OPEN_ALWAYS;
            break;
        default:
            return {FileCode::InvalidArgument, 0};
        }
        WidePath native;
        auto valid = native.Initialize(path, bytes);
        if (!valid) {
            return valid;
        }
        void* storage = AlignedAllocate(sizeof(WindowsFileHandle), alignof(WindowsFileHandle));
        if (!storage) {
            return {FileCode::OutOfMemory, 0};
        }
        HANDLE handle = CreateFileW(native.Value(), access,
                                    FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
                                    disposition, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (handle == INVALID_HANDLE_VALUE) {
            const auto failure = NativeError(GetLastError());
            AlignedFree(storage);
            return failure;
        }
        // FILE_TYPE_UNKNOWN은 유효한 unknown과 OS 실패 모두를 나타낸다. 마지막 오류를
        // 초기화한 다음 즉시 캡처해야 이전 API의 오류를 잘못 전파하지 않는다.
        const auto fileType = detail::QueryFileType(handle, fileTypeOps);
        if (fileType.type != FILE_TYPE_DISK) {
            if (!CloseHandle(handle)) {
                Fatal("Windows file open rollback failed");
            }
            AlignedFree(storage);
            return fileType.error != ERROR_SUCCESS ? NativeError(fileType.error)
                                                   : FileStatus{FileCode::Unsupported, 0};
        }
        out = ::new (storage) WindowsFileHandle(handle, mode != FileOpenMode::ReadExisting);
        return {};
    }
    FileStatus FileExists(const char* path, usize bytes, bool& exists) noexcept override {
        WidePath native;
        auto valid = native.Initialize(path, bytes);
        if (!valid) {
            return valid;
        }
        // reparse point 자체가 아니라 기본 CreateFile 의미로 연 대상의 유형을 확인한다.
        HANDLE handle = CreateFileW(native.Value(), FILE_READ_ATTRIBUTES,
                                    FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
                                    OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, nullptr);
        if (handle == INVALID_HANDLE_VALUE) {
            const DWORD error = GetLastError();
            if (error == ERROR_FILE_NOT_FOUND || error == ERROR_PATH_NOT_FOUND) {
                exists = false;
                return {};
            }
            if (error == ERROR_CANT_ACCESS_FILE && detail::PathIsAppAlias(native.Value())) {
                exists = true;
                return {};
            }
            return NativeError(error);
        }
        const auto type = detail::QueryFileType(handle, fileTypeOps);
        FileStatus result{};
        bool found = false;
        if (type.error != ERROR_SUCCESS) {
            result = NativeError(type.error);
        } else if (type.type == FILE_TYPE_DISK) {
            BY_HANDLE_FILE_INFORMATION info{};
            if (!GetFileInformationByHandle(handle, &info)) {
                result = NativeError(GetLastError());
            } else {
                found = (info.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) == 0;
            }
        }
        if (!CloseHandle(handle)) {
            return NativeError(GetLastError());
        }
        if (result) {
            exists = found;
        }
        return result;
    }
    FileStatus Delete(const char* path, usize bytes) noexcept override {
        WidePath native;
        auto valid = native.Initialize(path, bytes);
        if (!valid) {
            return valid;
        }
        if (DeleteFileW(native.Value())) {
            return {};
        }
        const DWORD error = GetLastError();
        // 디렉터리 link는 RemoveDirectoryW로 link 자체를 지운다. 실제 디렉터리는 WrongType이다.
        const DWORD attributes = GetFileAttributesW(native.Value());
        if (attributes != INVALID_FILE_ATTRIBUTES && (attributes & FILE_ATTRIBUTE_DIRECTORY) != 0) {
            // link(이름 대체 reparse point)만 지운다. 다른 reparse point가 붙은 실제 디렉터리는
            // WrongType이다.
            if (detail::PathIsLink(native.Value())) {
                if (!RemoveDirectoryW(native.Value())) {
                    return NativeError(GetLastError());
                }
                return {};
            }
            return {FileCode::WrongType, static_cast<uint32>(error)};
        }
        return NativeError(error);
    }

    FileStatus Stat(const char* path, usize bytes, FileInfo& info) noexcept override {
        WidePath native;
        auto valid = native.Initialize(path, bytes);
        if (!valid) {
            return valid;
        }
        // 경로 자체(link를 따라가지 않음)로 link 여부를 정한다.
        const bool isLink = detail::PathIsLink(native.Value());
        // 대상 정보는 link를 따라가 연 handle에서 읽는다. 디렉터리도 열 수 있게 backup semantics를
        // 쓴다.
        HANDLE handle = CreateFileW(native.Value(), FILE_READ_ATTRIBUTES,
                                    FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
                                    OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, nullptr);
        if (handle == INVALID_HANDLE_VALUE) {
            return NativeError(GetLastError());
        }
        BY_HANDLE_FILE_INFORMATION data{};
        FileStatus result{};
        FileInfo filled;
        if (!GetFileInformationByHandle(handle, &data)) {
            result = NativeError(GetLastError());
        } else {
            const bool directory = (data.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0;
            if (directory) {
                filled.type = FileType::Directory;
            } else {
                const auto type = detail::QueryFileType(handle, fileTypeOps);
                filled.type = type.type == FILE_TYPE_DISK ? FileType::File : FileType::Other;
                if (filled.type == FileType::File) {
                    filled.size =
                        (static_cast<uint64>(data.nFileSizeHigh) << 32) | data.nFileSizeLow;
                }
            }
            filled.isLink = isLink;
            filled.readOnly = (data.dwFileAttributes & FILE_ATTRIBUTE_READONLY) != 0;
            filled.modifiedTicks = detail::FileTimeToTicks(data.ftLastWriteTime);
        }
        if (!CloseHandle(handle)) {
            return NativeError(GetLastError());
        }
        if (result) {
            info = filled;
        }
        return result;
    }

    FileStatus MakeDirectory(const char* path, usize bytes) noexcept override {
        WidePath native;
        auto valid = native.Initialize(path, bytes);
        if (!valid) {
            return valid;
        }
        if (!CreateDirectoryW(native.Value(), nullptr)) {
            return NativeError(GetLastError());
        }
        return {};
    }

    FileStatus DeleteDirectory(const char* path, usize bytes) noexcept override {
        WidePath native;
        auto valid = native.Initialize(path, bytes);
        if (!valid) {
            return valid;
        }
        if (!RemoveDirectoryW(native.Value())) {
            return NativeError(GetLastError());
        }
        return {};
    }

    FileStatus EnumerateDirectory(const char* path, usize bytes, DirectoryVisitor visitor,
                                  void* context) noexcept override {
        if (visitor == nullptr) {
            return {FileCode::InvalidArgument, 0};
        }
        WidePath native;
        auto valid = native.Initialize(path, bytes);
        if (!valid) {
            return valid;
        }
        const DWORD attributes = GetFileAttributesW(native.Value());
        if (attributes == INVALID_FILE_ATTRIBUTES) {
            return NativeError(GetLastError());
        }
        if ((attributes & FILE_ATTRIBUTE_DIRECTORY) == 0) {
            return {FileCode::WrongType, 0};
        }
        // "<path>\*" 패턴을 만든다.
        usize units = 0;
        while (native.Value()[units] != L'\0') {
            ++units;
        }
        // "C:"(드라이브 상대)는 "C:*"로 그 드라이브의 현재 디렉터리를 연다.
        const bool driveRelative = units == 2 && native.Value()[1] == L':';
        const bool hasSeparator =
            driveRelative || (units != 0 && (native.Value()[units - 1] == L'\\' ||
                                             native.Value()[units - 1] == L'/'));
        const usize patternUnits = units + (hasSeparator ? 1 : 2);
        auto* pattern = static_cast<wchar_t*>(
            AlignedAllocate((patternUnits + 1) * sizeof(wchar_t), alignof(wchar_t)));
        if (pattern == nullptr) {
            return {FileCode::OutOfMemory, 0};
        }
        for (usize index = 0; index < units; ++index) {
            pattern[index] = native.Value()[index];
        }
        usize cursor = units;
        if (!hasSeparator) {
            pattern[cursor++] = L'\\';
        }
        pattern[cursor++] = L'*';
        pattern[cursor] = L'\0';
        WIN32_FIND_DATAW data{};
        HANDLE find = FindFirstFileExW(pattern, FindExInfoBasic, &data, FindExSearchNameMatch,
                                       nullptr, FIND_FIRST_EX_LARGE_FETCH);
        AlignedFree(pattern);
        if (find == INVALID_HANDLE_VALUE) {
            const DWORD error = GetLastError();
            return error == ERROR_FILE_NOT_FOUND ? FileStatus{} : NativeError(error);
        }
        FileStatus result{};
        for (;;) {
            const wchar_t* name = data.cFileName;
            const bool dot =
                name[0] == L'.' && (name[1] == L'\0' || (name[1] == L'.' && name[2] == L'\0'));
            if (!dot) {
                char utf8[MAX_PATH * 3 + 1];
                DirectoryEntry entry;
                const windows::TextConversion converted =
                    windows::ConvertWideToUtf8(name, windows::WideLength(data.cFileName), utf8,
                                               sizeof(utf8), windows::TextFit::Exact);
                if (!converted) {
                    result = {FileCode::SystemError, ERROR_NO_UNICODE_TRANSLATION};
                    break;
                }
                entry.name = utf8;
                entry.nameBytes = converted.length;
                const bool directory = (data.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0;
                entry.info.type = directory ? FileType::Directory : FileType::File;
                entry.info.isLink = detail::IsLinkReparse(data.dwFileAttributes, data.dwReserved0);
                entry.info.readOnly = (data.dwFileAttributes & FILE_ATTRIBUTE_READONLY) != 0;
                if (!directory && !entry.info.isLink) {
                    entry.info.size =
                        (static_cast<uint64>(data.nFileSizeHigh) << 32) | data.nFileSizeLow;
                }
                entry.info.modifiedTicks = detail::FileTimeToTicks(data.ftLastWriteTime);
                if (!visitor(entry, context)) {
                    break;
                }
            }
            if (!FindNextFileW(find, &data)) {
                const DWORD error = GetLastError();
                if (error != ERROR_NO_MORE_FILES) {
                    result = NativeError(error);
                }
                break;
            }
        }
        if (!FindClose(find)) {
            return NativeError(GetLastError());
        }
        return result;
    }

    FileStatus Move(const char* from, usize fromBytes, const char* to, usize toBytes,
                    bool replaceExisting) noexcept override {
        WidePath source;
        auto valid = source.Initialize(from, fromBytes);
        if (!valid) {
            return valid;
        }
        WidePath target;
        valid = target.Initialize(to, toBytes);
        if (!valid) {
            return valid;
        }
        // 플랫폼 간 결과를 맞춘다: 디렉터리는 기존 대상을 덮어쓰지 않고(AlreadyExists), 파일과
        // 디렉터리가 섞이면 WrongType이다. 대상이 원본과 같은 파일이면(대소문자만 바꾸는 이름
        // 변경 등) OS에 맡긴다.
        const DWORD sourceAttributes = GetFileAttributesW(source.Value());
        if (sourceAttributes == INVALID_FILE_ATTRIBUTES) {
            return NativeError(GetLastError());
        }
        const DWORD targetAttributes = GetFileAttributesW(target.Value());
        if (targetAttributes != INVALID_FILE_ATTRIBUTES &&
            !detail::SameFileObject(source.Value(), target.Value())) {
            // link는 POSIX lstat처럼 link 자체(디렉터리 아님)로 본다.
            const bool sourceDirectory = (sourceAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0 &&
                                         !detail::PathIsLink(source.Value());
            const bool targetDirectory = (targetAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0 &&
                                         !detail::PathIsLink(target.Value());
            if (sourceDirectory != targetDirectory) {
                return {FileCode::WrongType, 0};
            }
            if (sourceDirectory || !replaceExisting) {
                return {FileCode::AlreadyExists, ERROR_ALREADY_EXISTS};
            }
        }
        // 파일을 덮어쓰는 이동은 POSIX 의미 rename으로 한다. 일반 rename(MoveFileExW)은 다른
        // 프로세스(백신·색인기 등)가 대상을 잠깐 열고 있기만 해도 ERROR_ACCESS_DENIED로 실패하지만,
        // POSIX 의미 rename은 열린 대상(삭제 공유)도 이름에서 떼어 내고 바꾼다.
        const bool sourceIsDirectory = (sourceAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0 &&
                                       !detail::PathIsLink(source.Value());
        if (replaceExisting && !sourceIsDirectory) {
            RenameInfo info;
            const FileStatus built = info.Build(target.Value());
            if (!built) {
                return built;
            }
            const DWORD error = RenameReplacing(source.Value(), target.Value(), info);
            return error == ERROR_SUCCESS ? FileStatus{} : NativeError(error);
        }
        // MOVEFILE_COPY_ALLOWED를 쓰지 않으므로 다른 volume이면
        // ERROR_NOT_SAME_DEVICE(Unsupported)다.
        if (!MoveFileExW(source.Value(), target.Value(),
                         replaceExisting ? MOVEFILE_REPLACE_EXISTING : 0)) {
            return NativeError(GetLastError());
        }
        return {};
    }

    // 대상 전체 경로를 담은 이름 변경 정보(FILE_RENAME_INFO)다. 소멸 때 놓는다.
    struct RenameInfo {
        FILE_RENAME_INFO* info = nullptr;
        usize bytes = 0;
        // 전체 경로의 UTF-16 단위 수(끝 NUL 제외)다.
        DWORD units = 0;

        RenameInfo() noexcept = default;
        RenameInfo(const RenameInfo&) = delete;
        RenameInfo& operator=(const RenameInfo&) = delete;

        ~RenameInfo() noexcept {
            if (info != nullptr) {
                AlignedFree(info);
            }
        }

        // target의 전체 경로로 덮어쓰기·POSIX 의미 이름 변경 정보를 만든다.
        FileStatus Build(const wchar_t* target) noexcept {
            const DWORD fullUnits = GetFullPathNameW(target, 0, nullptr, nullptr);
            if (fullUnits == 0) {
                return NativeError(GetLastError());
            }
            bytes = sizeof(FILE_RENAME_INFO) + fullUnits * sizeof(wchar_t);
            info =
                static_cast<FILE_RENAME_INFO*>(AlignedAllocate(bytes, alignof(FILE_RENAME_INFO)));
            if (info == nullptr) {
                return {FileCode::OutOfMemory, 0};
            }
            platform::MemorySet(info, 0, bytes);
            units = GetFullPathNameW(target, fullUnits, info->FileName, nullptr);
            if (units == 0 || units >= fullUnits) {
                return NativeError(GetLastError());
            }
            info->Flags = FILE_RENAME_FLAG_REPLACE_IF_EXISTS | FILE_RENAME_FLAG_POSIX_SEMANTICS;
            info->RootDirectory = nullptr;
            info->FileNameLength = units * sizeof(wchar_t);
            return {};
        }
    };

    // source(파일·link 자체)를 info의 대상 이름으로 바꾸며 기존 대상을 덮어쓴다. POSIX 의미
    // rename을 먼저 쓰고, 지원하지 않는 볼륨(FAT·일부 네트워크 FS)이면 일반 rename으로 대신한다.
    // 일반 rename도 대상이 있으면 원자적으로 바꾸고 실패하면 대상을 건드리지 않는다(ReplaceFileW는
    // 이전 대상의 속성·스트림을 합치고 일부 실패에서 대상을 지운 채 남기므로 쓰지 않는다). 두 경로
    // 모두 이름만 바꾸므로 이전 대상의 속성·ACL·스트림을 승계하지 않는다. 성공이면
    // ERROR_SUCCESS, 아니면 Win32 오류 코드다.
    static DWORD RenameReplacing(const wchar_t* source, const wchar_t* target,
                                 const RenameInfo& info) noexcept {
        // OPEN_REPARSE_POINT: 검사 뒤 원본이 link로 바뀌어도 link를 따라가지 않는다.
        // BACKUP_SEMANTICS: 디렉터리 link 자체도 연다.
        HANDLE file = CreateFileW(
            source, DELETE | SYNCHRONIZE, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
            nullptr, OPEN_EXISTING, FILE_FLAG_OPEN_REPARSE_POINT | FILE_FLAG_BACKUP_SEMANTICS,
            nullptr);
        if (file == INVALID_HANDLE_VALUE) {
            return GetLastError();
        }
        const BOOL renamed = SetFileInformationByHandle(file, FileRenameInfoEx, info.info,
                                                        static_cast<DWORD>(info.bytes));
        const DWORD renameError = renamed ? ERROR_SUCCESS : GetLastError();
        CloseHandle(file);
        if (renamed) {
            return ERROR_SUCCESS;
        }
        if (renameError != ERROR_INVALID_PARAMETER && renameError != ERROR_NOT_SUPPORTED &&
            renameError != ERROR_INVALID_FUNCTION) {
            return renameError;
        }
        return MoveFileExW(source, target, MOVEFILE_REPLACE_EXISTING) ? ERROR_SUCCESS
                                                                      : GetLastError();
    }

    FileStatus Replace(const char* from, usize fromBytes, const char* to,
                       usize toBytes) noexcept override {
        // 원본·대상을 확인한 뒤 POSIX 의미 rename을 시도하고, 지원하지 않는 볼륨은 일반 rename으로
        // 대신한다. 두 경로 모두 이름만 바꾸므로 이전 대상의 속성·ACL·스트림을 승계하지 않는다.
        WidePath source;
        auto valid = source.Initialize(from, fromBytes);
        if (!valid) {
            return valid;
        }
        WidePath target;
        valid = target.Initialize(to, toBytes);
        if (!valid) {
            return valid;
        }
        const DWORD sourceAttributes = GetFileAttributesW(source.Value());
        if (sourceAttributes == INVALID_FILE_ATTRIBUTES) {
            return NativeError(GetLastError());
        }
        // 원본은 일반 파일만 받는다. link를 따라가면 link가 가리키던 파일이 옮겨진다.
        if ((sourceAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0 ||
            detail::PathIsLink(source.Value())) {
            return {FileCode::WrongType, 0};
        }
        const DWORD targetAttributes = GetFileAttributesW(target.Value());
        const bool targetExists = targetAttributes != INVALID_FILE_ATTRIBUTES;
        if (targetExists) {
            if ((targetAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0 ||
                detail::PathIsLink(target.Value())) {
                return {FileCode::WrongType, 0};
            }
            if ((targetAttributes & FILE_ATTRIBUTE_READONLY) != 0) {
                return {FileCode::AccessDenied, ERROR_ACCESS_DENIED};
            }
        }
        // 이름 변경 정보에는 대상의 전체 경로가 필요하다.
        RenameInfo info;
        const FileStatus built = info.Build(target.Value());
        if (!built) {
            return built;
        }
        // 이름 변경을 매체에 남기려면 대상의 부모 디렉터리를 flush해야 한다. 그 디렉터리는 rename
        // 전에 연다: 열기 실패를 교체 뒤에 알리면 호출자가 이전 내용이 남았다고 오판한다(POSIX와
        // 같다). 부모는 전체 경로의 마지막 구분자까지다(끝 구분자를 남겨 "C:\"·UNC share 루트도
        // 연다).
        usize cut = info.units;
        while (cut > 0 && info.info->FileName[cut - 1] != L'\\' &&
               info.info->FileName[cut - 1] != L'/') {
            --cut;
        }
        if (cut == 0) {
            return {FileCode::InvalidArgument, 0};
        }
        auto* parent =
            static_cast<wchar_t*>(AlignedAllocate((cut + 1) * sizeof(wchar_t), alignof(wchar_t)));
        if (parent == nullptr) {
            return {FileCode::OutOfMemory, 0};
        }
        platform::MemoryCopy(parent, info.info->FileName, cut * sizeof(wchar_t));
        parent[cut] = L'\0';
        HANDLE directory = OpenDirectoryForFlush(parent);
        AlignedFree(parent);
        if (directory == INVALID_HANDLE_VALUE) {
            return ReplaceError(GetLastError());
        }
        const DWORD renameError = RenameReplacing(source.Value(), target.Value(), info);
        if (renameError != ERROR_SUCCESS) {
            CloseHandle(directory);
            return ReplaceError(renameError);
        }
        // 교체는 이미 보인다. flush만 실패하면 되돌리지 않고 NotDurable로 알린다.
        const FileStatus flushed = FlushDirectoryHandle(directory);
        CloseHandle(directory);
        return flushed;
    }

    // Replace 실패 코드다. 공유 위반은 다른 프로세스가 원본·대상을 공유 없이 연 경우(Busy)이고,
    // 접근 거부는 권한·읽기 전용(AccessDenied)이다.
    static FileStatus ReplaceError(DWORD error) noexcept {
        if (error == ERROR_SHARING_VIOLATION || error == ERROR_LOCK_VIOLATION) {
            return {FileCode::Busy, error};
        }
        return NativeError(error);
    }

    // 디렉터리 항목 변경을 매체에 내리기 위해 디렉터리를 연다(link는 따라간다). FlushFileBuffers는
    // 쓰기 권한이 있는 handle을 요구하므로 FILE_ADD_FILE(항목을 만들 권한)로 연다. 관리자 권한은
    // 필요 없다.
    static HANDLE OpenDirectoryForFlush(const wchar_t* path) noexcept {
        return CreateFileW(path, FILE_ADD_FILE | FILE_READ_ATTRIBUTES | SYNCHRONIZE,
                           FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
                           OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, nullptr);
    }

    // 연 디렉터리의 항목 변경을 매체에 내린다. 디렉터리 flush를 지원하지 않는 FS
    // (ERROR_INVALID_FUNCTION·ERROR_NOT_SUPPORTED)는 그 FS가 주는 보장이 전부라 성공이다(POSIX의
    // EINVAL·ENOTSUP과 같다). 그 밖의 실패는 변경이 이미 보이므로 NotDurable이다.
    static FileStatus FlushDirectoryHandle(HANDLE directory) noexcept {
        if (FlushFileBuffers(directory)) {
            return {};
        }
        const DWORD error = GetLastError();
        if (error == ERROR_INVALID_FUNCTION || error == ERROR_NOT_SUPPORTED) {
            return {};
        }
        return {FileCode::NotDurable, error};
    }

    FileStatus SetModifiedTime(const char* path, usize bytes,
                               int64 modifiedTicks) noexcept override {
        // FileInfo tick(0001-01-01부터)을 FILETIME(1601-01-01부터)으로 바꾼다.
        constexpr int64 Epoch1601 = FileTicksSettableAfter;
        if (modifiedTicks <= FileTicksSettableAfter || modifiedTicks > FileTicksSettableLast) {
            return {FileCode::InvalidArgument, 0};
        }
        WidePath native;
        auto valid = native.Initialize(path, bytes);
        if (!valid) {
            return valid;
        }
        HANDLE file = CreateFileW(native.Value(), FILE_WRITE_ATTRIBUTES,
                                  FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
                                  OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, nullptr);
        if (file == INVALID_HANDLE_VALUE) {
            return NativeError(GetLastError());
        }
        const uint64 fileTime = static_cast<uint64>(modifiedTicks - Epoch1601);
        FILETIME time;
        time.dwLowDateTime = static_cast<DWORD>(fileTime);
        time.dwHighDateTime = static_cast<DWORD>(fileTime >> 32);
        const BOOL set = SetFileTime(file, nullptr, nullptr, &time);
        const DWORD error = set ? ERROR_SUCCESS : GetLastError();
        CloseHandle(file);
        return set ? FileStatus{} : NativeError(error);
    }

    FileStatus SyncDirectory(const char* path, usize bytes) noexcept override {
        // 종류를 먼저 읽기 권한으로 확인한 뒤(파일을 쓰기 권한으로 열지 않는다) 디렉터리를 항목
        // 추가 권한으로 열어 flush한다. link는 따라간다(다른 volume의 디렉터리여도 그 volume에
        // 내린다).
        WidePath native;
        auto valid = native.Initialize(path, bytes);
        if (!valid) {
            return valid;
        }
        HANDLE handle = CreateFileW(native.Value(), FILE_READ_ATTRIBUTES,
                                    FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
                                    OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, nullptr);
        if (handle == INVALID_HANDLE_VALUE) {
            return NativeError(GetLastError());
        }
        BY_HANDLE_FILE_INFORMATION data{};
        const BOOL queried = GetFileInformationByHandle(handle, &data);
        const DWORD error = queried ? ERROR_SUCCESS : GetLastError();
        CloseHandle(handle);
        if (!queried) {
            return NativeError(error);
        }
        if ((data.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) == 0) {
            return {FileCode::WrongType, 0};
        }
        HANDLE directory = OpenDirectoryForFlush(native.Value());
        if (directory == INVALID_HANDLE_VALUE) {
            return NativeError(GetLastError());
        }
        const FileStatus flushed = FlushDirectoryHandle(directory);
        CloseHandle(directory);
        return flushed;
    }

    FileStatus Copy(const char* from, usize fromBytes, const char* to, usize toBytes,
                    bool replaceExisting) noexcept override {
        WidePath source;
        auto valid = source.Initialize(from, fromBytes);
        if (!valid) {
            return valid;
        }
        WidePath target;
        valid = target.Initialize(to, toBytes);
        if (!valid) {
            return valid;
        }
        const DWORD attributes = GetFileAttributesW(source.Value());
        if (attributes == INVALID_FILE_ATTRIBUTES) {
            return NativeError(GetLastError());
        }
        if ((attributes & FILE_ATTRIBUTE_DIRECTORY) != 0) {
            return {FileCode::WrongType, 0};
        }
        // 같은 파일 객체(hard link 등)로의 복사는 원본을 지키기 위해 거부한다(POSIX와 같은 결과).
        if (replaceExisting && detail::SameFileObject(source.Value(), target.Value(), true)) {
            return {FileCode::InvalidArgument, 0};
        }
        // CopyFileW는 실패하면 만들던 대상 파일을 지운다.
        if (!CopyFileW(source.Value(), target.Value(), replaceExisting ? FALSE : TRUE)) {
            return NativeError(GetLastError());
        }
        return {};
    }
};
} // namespace

FileSystem& PhysicalFileSystem() noexcept {
    static WindowsFileSystem system;
    return system;
}
namespace detail {

FileStatus LockFileOpen(const char* path, usize bytes, uptr& handle) noexcept {
    WidePath native;
    if (const FileStatus valid = native.Initialize(path, bytes); !valid) {
        return valid;
    }
    // LockFileEx에는 읽기 권한이면 충분하다. 삭제 공유를 주지 않아 연 동안 잠금 파일을 지우거나
    // 이름을 바꾸거나 다른 파일로 교체할 수 없다(잠금 우회 방지).
    HANDLE file = CreateFileW(native.Value(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE,
                              nullptr, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) {
        const DWORD error = GetLastError();
        // 다른 쪽이 삭제 중(삭제 공유로 열린)인 잠금 파일이다. 잠시 뒤 다시 시도할 일이다.
        return error == ERROR_SHARING_VIOLATION ? FileStatus{FileCode::Busy, error}
                                                : NativeError(error);
    }
    handle = reinterpret_cast<uptr>(file);
    return {};
}

FileStatus LockFileIsCurrent(const char*, usize, uptr, bool& current) noexcept {
    current = true;
    return {};
}

FileStatus LockFileTry(uptr handle, bool& acquired) noexcept {
    OVERLAPPED region{};
    if (LockFileEx(reinterpret_cast<HANDLE>(handle),
                   LOCKFILE_EXCLUSIVE_LOCK | LOCKFILE_FAIL_IMMEDIATELY, 0, 1, 0, &region)) {
        acquired = true;
        return {};
    }
    const DWORD error = GetLastError();
    if (error == ERROR_LOCK_VIOLATION || error == ERROR_IO_PENDING) {
        acquired = false;
        return {};
    }
    return NativeError(error);
}

void LockFileClose(uptr handle, bool held) noexcept {
    auto file = reinterpret_cast<HANDLE>(handle);
    if (held) {
        OVERLAPPED region{};
        UnlockFileEx(file, 0, 1, 0, &region);
    }
    CloseHandle(file);
}

} // namespace detail

} // namespace rocks::platform
