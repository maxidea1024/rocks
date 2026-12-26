#include "CommandletFiles.h"

#include <Crypto/Bytes.h>
#include <Crypto/Random.h>

#include <Core/Text/StringBuilder.h>
#include <Platform/Memory.h>

namespace rocks::commandlet_host {

namespace {

// 파일 오류 한 줄의 버퍼 byte 수다(경로는 인수 상한까지 들어간다).
constexpr usize FileMessageBytes = CommandletRegistry::MaxArgumentBytes + 256;

} // namespace

PathText::PathText(StringView path) noexcept {
    const usize bytes = path.ByteCount() < sizeof(text) - 1 ? path.ByteCount() : sizeof(text) - 1;
    platform::MemoryCopy(text, path.Data(), bytes);
    text[bytes] = '\0';
}

Result<int32> ReportFileFailure(CommandletOutput& output, StringView command, const char* action,
                                StringView path, platform::FileStatus status) noexcept {
    char storage[FileMessageBytes];
    FixedStringBuilder text{Span<char>(storage)};
    (void)text.TryAppendFormat("{}: cannot {} '{}' (file code {}, native error {})\n", command,
                               action, path, static_cast<int32>(status.code), status.nativeError);
    auto written = output.write(output.context, CommandletStream::Error, text.View());
    return written ? Result<int32>::Success(1) : Result<int32>::Failure(written.Error());
}

bool ReadCommandFile(CommandletOutput& output, StringView command, StringView path,
                     Array<uint8>& bytes, Result<int32>& failure) noexcept {
    const PathText native(path);
    platform::File file;
    if (const platform::FileStatus opened =
            file.Open(native.text, platform::FileOpenMode::ReadExisting);
        !opened) {
        failure = ReportFileFailure(output, command, "open", path, opened);
        return false;
    }

    uint64 size = 0;
    if (const platform::FileStatus sized = file.Size(size); !sized) {
        failure = ReportFileFailure(output, command, "size", path, sized);
        return false;
    }

    if (!bytes.TryResize(static_cast<usize>(size))) {
        failure = Result<int32>::Failure(ErrorCode::OutOfMemory);
        return false;
    }

    if (const platform::FileTransfer read = file.ReadExact(bytes.Data(), bytes.Size());
        !read.status) {
        failure = ReportFileFailure(output, command, "read", path, read.status);
        return false;
    }

    return true;
}

bool CreateCommandFile(CommandletOutput& output, StringView command, const PathText& path,
                       StringView shown, platform::File& file, Result<int32>& failure) noexcept {
    if (const platform::FileStatus opened = file.Open(path.text, platform::FileOpenMode::CreateNew);
        !opened) {
        failure = ReportFileFailure(output, command, "create", shown, opened);
        return false;
    }

    return true;
}

bool WriteCommandFileAndClose(CommandletOutput& output, StringView command, StringView shown,
                              platform::File& file, Span<const uint8> bytes,
                              Result<int32>& failure) noexcept {
    if (const platform::FileTransfer written = file.WriteAll(bytes.Data(), bytes.Size());
        !written.status) {
        failure = ReportFileFailure(output, command, "write", shown, written.status);
        return false;
    }

    if (const platform::FileStatus closed = file.Close(); !closed) {
        failure = ReportFileFailure(output, command, "close", shown, closed);
        return false;
    }

    return true;
}

Result<int32> WriteNewCommandFile(CommandletOutput& output, StringView command, StringView path,
                                  Span<const uint8> bytes) noexcept {
    const PathText native(path);
    platform::File file;
    Result<int32> failure = Result<int32>::Success(0);
    if (!CreateCommandFile(output, command, native, path, file, failure) ||
        !WriteCommandFileAndClose(output, command, path, file, bytes, failure)) {
        return failure;
    }

    return Result<int32>::Success(0);
}

namespace {

// 출력 파일을 쓸 임시 파일은 "<출력>.<무작위 hex>.tmp"다(쓴 뒤 Replace로 바꾼다 — CS1 원자적 교체).
// 무작위 부분이 있어 같은 출력을 동시에 서명해도 임시 파일이 겹치지 않고, CreateNew로 만들어 남의
// 파일을 덮어쓰지 않는다.
constexpr StringView TemporarySuffix = ".tmp";
constexpr usize TemporaryRandomBytes = 8;

// path 뒤에 "."·무작위 hex·접미사를 붙인 NUL 종료 경로다. 인수 상한 안의 경로는 늘 들어가므로
// valid가 거짓인 것은 OS 난수 실패뿐이다.
struct TemporaryPath {
    explicit TemporaryPath(StringView path) noexcept {
        uint8 random[TemporaryRandomBytes];
        char hex[TemporaryRandomBytes * 2 + 1];
        FixedStringBuilder builder{Span<char>(text, sizeof(text) - 1)};
        valid = crypto::TryFillRandom(Span<uint8>(random)).IsOk() &&
                crypto::TryToHex(Span<const uint8>(random), Span<char>(hex)).IsOk() &&
                builder.TryAppend(path).IsOk() && builder.TryAppend(".").IsOk() &&
                builder.TryAppend(StringView(hex, TemporaryRandomBytes * 2)).IsOk() &&
                builder.TryAppend(TemporarySuffix).IsOk();
        bytes = builder.View().ByteCount();
        text[bytes] = '\0';
    }

    char text[CommandletRegistry::MaxArgumentBytes + 1 + TemporaryRandomBytes * 2 + 8];
    usize bytes = 0;
    bool valid = false;
};

} // namespace

Result<int32> ReplaceCommandFile(CommandletOutput& output, StringView command, StringView path,
                                 Span<const uint8> bytes) noexcept {
    const PathText target(path);
    const TemporaryPath temporary(path);
    if (!temporary.valid) {
        char storage[256];
        FixedStringBuilder text{Span<char>(storage)};
        (void)text.TryAppendFormat("{}: cannot make a temporary file name (OS random failure)\n",
                                   command);
        auto written = output.write(output.context, CommandletStream::Error, text.View());
        return written ? Result<int32>::Success(1) : Result<int32>::Failure(written.Error());
    }

    const StringView temporaryView(temporary.text, temporary.bytes);
    platform::File file;
    if (const platform::FileStatus opened =
            file.Open(temporary.text, platform::FileOpenMode::CreateNew);
        !opened) {
        return ReportFileFailure(output, command, "create", temporaryView, opened);
    }

    platform::FileStatus status = file.WriteAll(bytes.Data(), bytes.Size()).status;
    const char* action = "write";
    if (status) {
        status = file.Flush();
        action = "flush";
    }

    const platform::FileStatus closed = file.Close();
    if (status && !closed) {
        status = closed;
        action = "close";
    }

    platform::FileSystem& files = platform::PhysicalFileSystem();
    if (!status) {
        (void)files.Delete(temporary.text, temporary.bytes);
        return ReportFileFailure(output, command, action, temporaryView, status);
    }

    if (const platform::FileStatus replaced = files.Replace(
            temporary.text, temporary.bytes, target.text, platform::CStringLength(target.text));
        !replaced) {
        (void)files.Delete(temporary.text, temporary.bytes);
        return ReportFileFailure(output, command, "replace", path, replaced);
    }

    return Result<int32>::Success(0);
}

} // namespace rocks::commandlet_host
