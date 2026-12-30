#include <HostConfig/EngineFiles.h>
#include <HostConfig/HostSettings.h>

#include <Core/FileRead.h>
#include <Platform/File.h>

namespace rocks {

namespace {

// 경로 버퍼 byte 수다.
constexpr usize PathBytes = 1024;

} // namespace

Result<void> ReadEngineFile(StringView relative, uint64 maxBytes, Array<uint8>& out) noexcept {
    char path[PathBytes] = {};
    auto found = FindEngineDirectory(Span<char>(path, sizeof(path)));
    if (!found) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    usize length = found.Value();
    if (length + 1 + relative.ByteCount() + 1 > PathBytes) {
        return Result<void>::Failure(ErrorCode::Overflow);
    }

    path[length++] = '/';
    for (const char byte : relative) {
        path[length++] = byte;
    }

    bool existed = false;
    if (auto read = ReadWholeFile(platform::PhysicalFileSystem(), StringView(path, length),
                                  maxBytes, out, existed);
        !read) {
        return read;
    }

    return existed ? Result<void>::Success() : Result<void>::Failure(ErrorCode::NotFound);
}

} // namespace rocks
