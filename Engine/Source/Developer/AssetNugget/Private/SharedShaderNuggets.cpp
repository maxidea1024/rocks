#include "NuggetPath.h"

#include <AssetNugget/SharedShaderNuggets.h>
#include <Core/FileError.h>
#include <Platform/Environment.h>

namespace rocks {

namespace {

// 프로세스의 공유 폴더 경로다(빈 길이 = 공유하지 않음).
char sharedShaderNuggetPath[SharedShaderNuggetPathMaxBytes] = {};
usize sharedShaderNuggetPathBytes = 0;

} // namespace

Result<void> SetSharedShaderNuggetPath(StringView path) noexcept {
    if (path.ByteCount() > SharedShaderNuggetPathMaxBytes) {
        return Result<void>::Failure(ErrorCode::CapacityExceeded);
    }

    if (!path.IsEmpty() && !nugget_detail::IsAbsoluteNuggetPath(path)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    for (usize index = 0; index < path.ByteCount(); ++index) {
        sharedShaderNuggetPath[index] = path.Data()[index];
    }

    sharedShaderNuggetPathBytes = path.ByteCount();
    return Result<void>::Success();
}

StringView SharedShaderNuggetPath() noexcept {
    return StringView(sharedShaderNuggetPath, sharedShaderNuggetPathBytes);
}

Result<void> ApplySharedShaderNuggetVariable(String& problem) noexcept {
    char text[SharedShaderNuggetPathMaxBytes + 1];
    usize bytes = 0;
    const platform::FileStatus read =
        platform::ReadEnvironmentVariable(SharedShaderNuggetVariable, text, sizeof(text), bytes);
    return nugget_detail::ApplySharedShaderNuggetText(read ? ErrorCode::None : FileErrorCode(read),
                                                      read ? StringView(text, bytes) : StringView(),
                                                      problem);
}

} // namespace rocks
