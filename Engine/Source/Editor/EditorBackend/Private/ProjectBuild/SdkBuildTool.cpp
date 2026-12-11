#include <Core/FileError.h>
#include <Core/Text/StringBuilder.h>
#include <EditorBackend/ProjectBuild/SdkBuildTool.h>
#include <Platform/File.h>

namespace rocks::editor {
namespace {

bool IsPathSeparator(char value) noexcept {
    return value == '/' || value == '\\';
}

// path의 마지막 구성 요소를 뗀 부모의 byte 수를 쓴다. 더 올라갈 수 없으면(구성 요소 하나만 남음)
// false다. POSIX 뿌리 "/"는 1 byte로 남긴다.
bool TryParentBytes(StringView path, usize& parentBytes) noexcept {
    const char* text = path.Data();
    usize end = path.ByteCount();
    while (end > 0 && IsPathSeparator(text[end - 1])) {
        --end;
    }

    while (end > 0 && !IsPathSeparator(text[end - 1])) {
        --end;
    }

    if (end == 0) {
        return false;
    }

    usize trimmed = end;
    while (trimmed > 0 && IsPathSeparator(text[trimmed - 1])) {
        --trimmed;
    }

    parentBytes = trimmed == 0 ? 1 : trimmed;
    return true;
}

// directory 뒤에 '/'와 name을 이어 builder에 쓴다(directory가 구분자로 끝나면 구분자를 더하지
// 않는다). 칸을 넘으면 false다.
bool TryJoin(FixedStringBuilder& builder, StringView directory, StringView name) noexcept {
    builder.Clear();
    (void)builder.TryAppend(directory);
    const usize bytes = directory.ByteCount();
    if (bytes == 0 || !IsPathSeparator(directory.Data()[bytes - 1])) {
        (void)builder.TryAppend("/");
    }

    (void)builder.TryAppend(name);
    return !builder.Truncated();
}

// path가 일반 파일이면 true다. 없으면 false, 그 밖의 OS 오류는 status에 둔다.
bool IsRegularFile(StringView path, platform::FileStatus& status) noexcept {
    platform::FileInfo info;
    status = platform::PhysicalFileSystem().Stat(path.Data(), path.ByteCount(), info);
    if (status.code == platform::FileCode::NotFound) {
        status = {};
        return false;
    }

    return status && info.type == platform::FileType::File;
}

} // namespace

Result<void> FindSdkBuildTool(StringView executablePath, SdkBuildTool& out) noexcept {
    out.toolBytes = 0;
    out.sdkRootBytes = 0;
    usize directoryBytes = 0;
    if (!TryParentBytes(executablePath, directoryBytes)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    char candidate[SdkBuildTool::PathBytes];
    FixedStringBuilder builder{Span<char>(candidate)};
    for (;;) {
        const StringView directory(executablePath.Data(), directoryBytes);
        if (!TryJoin(builder, directory, SdkManifestFileName)) {
            return Result<void>::Failure(ErrorCode::CapacityExceeded);
        }

        platform::FileStatus status;
        if (IsRegularFile(builder.View(), status)) {
            if (directoryBytes >= SdkBuildTool::PathBytes) {
                return Result<void>::Failure(ErrorCode::CapacityExceeded);
            }

            FixedStringBuilder tool{Span<char>(out.tool)};
            if (!TryJoin(tool, directory, SdkBuildToolPath)) {
                return Result<void>::Failure(ErrorCode::CapacityExceeded);
            }

            if (!IsRegularFile(tool.View(), status)) {
                return Result<void>::Failure(status ? ErrorCode::CorruptData
                                                    : FileErrorCode(status));
            }

            out.toolBytes = tool.View().ByteCount();
            for (usize index = 0; index < directoryBytes; ++index) {
                out.sdkRoot[index] = directory.Data()[index];
            }

            out.sdkRootBytes = directoryBytes;
            return Result<void>::Success();
        }

        if (!status) {
            return Result<void>::Failure(FileErrorCode(status));
        }

        if (!TryParentBytes(directory, directoryBytes)) {
            return Result<void>::Failure(ErrorCode::NotFound);
        }
    }
}

} // namespace rocks::editor
