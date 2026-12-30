#include <Projects/EngineDirectory.h>

#include <Core/FileError.h>
#include <Core/Text/StringBuilder.h>
#include <Platform/File.h>
#include <Platform/Process.h>

namespace rocks {

namespace {

// FindEngineDirectory의 재정의다(빈 길이 = 없음).
char engineDirectoryOverride[MaxEngineDirectoryOverrideBytes + 1] = {};
usize engineDirectoryOverrideBytes = 0;

bool IsEnginePathSeparator(char c) noexcept {
    return c == '/' || c == '\\';
}

} // namespace

Result<void> SetEngineDirectoryOverride(StringView directory) noexcept {
    if (directory.ByteCount() > MaxEngineDirectoryOverrideBytes) {
        return Result<void>::Failure(ErrorCode::CapacityExceeded);
    }

    for (usize index = 0; index < directory.ByteCount(); ++index) {
        engineDirectoryOverride[index] = directory.Data()[index];
    }

    engineDirectoryOverride[directory.ByteCount()] = '\0';
    engineDirectoryOverrideBytes = directory.ByteCount();
    return Result<void>::Success();
}

Result<usize> FindEngineDirectory(Span<char> out) noexcept {
    if (engineDirectoryOverrideBytes != 0) {
        if (out.Size() <= engineDirectoryOverrideBytes) {
            return Result<usize>::Failure(ErrorCode::CapacityExceeded);
        }

        for (usize index = 0; index <= engineDirectoryOverrideBytes; ++index) {
            out[index] = engineDirectoryOverride[index];
        }

        return Result<usize>::Success(engineDirectoryOverrideBytes);
    }

    char executable[4096];
    usize length = 0;
    if (const platform::FileStatus found =
            platform::GetExecutablePath(executable, sizeof(executable), length);
        !found) {
        return Result<usize>::Failure(FileErrorCode(found));
    }

    constexpr StringView ConfigSuffix = "/Config";
    platform::FileSystem& files = platform::PhysicalFileSystem();
    while (length != 0) {
        // 마지막 경로 구분자 앞까지가 부모 폴더다.
        usize cut = length;
        while (cut != 0 && !IsEnginePathSeparator(executable[cut - 1])) {
            --cut;
        }

        if (cut == 0) {
            break;
        }

        length = cut - 1;
        FixedStringBuilder candidate{out};
        if (!candidate.TryAppendFormat("{}/Engine{}", StringView(executable, length),
                                       ConfigSuffix)) {
            return Result<usize>::Failure(ErrorCode::CapacityExceeded);
        }

        platform::FileInfo info;
        if (files.Stat(out.Data(), candidate.ByteCount(), info) &&
            info.type == platform::FileType::Directory) {
            const usize bytes = candidate.ByteCount() - ConfigSuffix.ByteCount();
            out[bytes] = '\0';
            return Result<usize>::Success(bytes);
        }
    }

    return Result<usize>::Failure(ErrorCode::NotFound);
}

} // namespace rocks
