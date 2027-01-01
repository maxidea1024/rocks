#include <ContentHashing/ContentHasher.h>
#include <Platform/File.h>
#include <Platform/Path.h>
#include <ThirdPartyStore/ThirdPartyStore.h>
#include <string.h>

namespace rocks::third_party {

namespace {

// 파일 해시(BLAKE3)를 계산할 때 한 번에 읽는 byte 수다.
constexpr usize DigestReadBytes = 64 * 1024;

StoredFileStatus Failure(StoredFileCode code, platform::FileStatus file = {}) noexcept {
    StoredFileStatus status;
    status.code = code;
    status.file = file;
    return status;
}

// 호스트 경로 문법의 절대 경로인지다. Windows는 "X:\"·"X:/"·"\\"로, POSIX는 '/'로 시작한다.
bool IsAbsolute(const char* path, usize bytes) noexcept {
    if (platform::HostPathStyle() == platform::PathStyle::Windows) {
        const bool drive =
            bytes >= 3 &&
            ((path[0] >= 'A' && path[0] <= 'Z') || (path[0] >= 'a' && path[0] <= 'z')) &&
            path[1] == ':' && (path[2] == '\\' || path[2] == '/');
        const bool unc = bytes >= 2 && path[0] == '\\' && path[1] == '\\';
        return drive || unc;
    }

    return bytes >= 1 && path[0] == '/';
}

// out에 <root>/<storeKey>/<relative>를 호스트 구분자로 쓴다('/'를 바꾼다). NUL로 끝난다.
bool ComposePath(const char* root, usize rootBytes, const char* storeKey, const char* relative,
                 char* out, usize capacity, usize& bytes) noexcept {
    const char separator = platform::NativePathSeparator();
    usize length = rootBytes;
    while (length > 1 && (root[length - 1] == '/' || root[length - 1] == '\\')) {
        --length;
    }

    const usize keyBytes = strlen(storeKey);
    const usize relativeBytes = strlen(relative);
    const usize total = length + 1 + keyBytes + 1 + relativeBytes;
    if (total + 1 > capacity) {
        return false;
    }

    memcpy(out, root, length);
    out[length] = separator;
    memcpy(out + length + 1, storeKey, keyBytes);
    out[length + 1 + keyBytes] = separator;
    char* tail = out + length + 2 + keyBytes;
    for (usize index = 0; index < relativeBytes; ++index) {
        tail[index] = relative[index] == '/' ? separator : relative[index];
    }

    out[total] = '\0';
    bytes = total;
    return true;
}

// path 파일의 크기와 해시를 file과 대조한다.
StoredFileStatus MatchFile(const StoredFile& file, const char* path, usize pathBytes) noexcept {
    platform::File stream;
    const platform::FileStatus opened = stream.Open(platform::PhysicalFileSystem(), path, pathBytes,
                                                    platform::FileOpenMode::ReadExisting);
    if (!opened) {
        return Failure(opened.code == platform::FileCode::NotFound ? StoredFileCode::NotBootstrapped
                                                                   : StoredFileCode::ReadFailed,
                       opened);
    }

    uint64 size = 0;
    if (const platform::FileStatus sized = stream.Size(size); !sized) {
        (void)stream.Close();
        return Failure(StoredFileCode::ReadFailed, sized);
    }

    if (size != file.size) {
        (void)stream.Close();
        return Failure(StoredFileCode::DigestMismatch);
    }

    ContentHasher hasher;
    uint8 buffer[DigestReadBytes];
    uint64 total = 0;
    while (true) {
        const platform::FileTransfer read = stream.Read(buffer, DigestReadBytes);
        if (!read.status) {
            (void)stream.Close();
            return Failure(StoredFileCode::ReadFailed, read.status);
        }

        if (read.bytes == 0) {
            break;
        }

        total += read.bytes;
        hasher.Update(Span<const uint8>(buffer, read.bytes));
    }

    if (const platform::FileStatus closed = stream.Close(); !closed) {
        return Failure(StoredFileCode::ReadFailed, closed);
    }

    // 크기를 본 뒤 파일이 바뀌었으면 읽은 양이 다르다.
    if (total != file.size || !(hasher.Finish() == file.hash)) {
        return Failure(StoredFileCode::DigestMismatch);
    }

    return {};
}

} // namespace

bool IsStoreRoot(const char* root, usize bytes) noexcept {
    return root != nullptr && bytes != 0 && memchr(root, '\0', bytes) == nullptr &&
           IsAbsolute(root, bytes);
}

StoredFileStatus VerifyStoredFile(const StoredFile& file, const char* root, usize rootBytes,
                                  char* path, usize capacity, usize& pathBytes) noexcept {
    pathBytes = 0;
    if (!IsStoreRoot(root, rootBytes) || file.storeKey == nullptr || file.path == nullptr) {
        return Failure(StoredFileCode::InvalidArgument);
    }

    if (!ComposePath(root, rootBytes, file.storeKey, file.path, path, capacity, pathBytes)) {
        return Failure(StoredFileCode::PathTooLong);
    }

    return MatchFile(file, path, pathBytes);
}

} // namespace rocks::third_party
