#include "ShellOutputFolder.h"

#include <Platform/Memory.h>

namespace rocks::editor {

namespace {

constexpr usize MaxFolderBytes = 512;
constexpr StringView ProjectPart = "/SelfTestProject";
constexpr StringView ContentPart = "/SelfTestProject/Content";
constexpr StringView RecentPart = "/SelfTestProject/Recent";
constexpr StringView MissingPart = "/SelfTestProject/MissingProject";

// 폴더 뒤에 part를 붙인 경로다. 읽는 쪽이 StringView를 오래 쥐므로 실행 내내 산다.
class FolderPath {
public:
    void Set(StringView folder, StringView part) noexcept {
        platform::MemoryCopy(bytes_, folder.Data(), folder.ByteCount());
        platform::MemoryCopy(bytes_ + folder.ByteCount(), part.Data(), part.ByteCount());
        size_ = folder.ByteCount() + part.ByteCount();
    }

    StringView View() const noexcept {
        return {bytes_, size_};
    }

private:
    char bytes_[MaxFolderBytes + MissingPart.ByteCount()] = {};
    usize size_ = 0;
};

struct FolderPaths {
    FolderPaths() noexcept {
        Set(DefaultShellOutputFolder);
    }

    void Set(StringView folder) noexcept {
        output.Set(folder, {});
        project.Set(folder, ProjectPart);
        content.Set(folder, ContentPart);
        recent.Set(folder, RecentPart);
        missing.Set(folder, MissingPart);
    }

    FolderPath output;
    FolderPath project;
    FolderPath content;
    FolderPath recent;
    FolderPath missing;
};

FolderPaths& Paths() noexcept {
    static FolderPaths paths;
    return paths;
}

} // namespace

Result<void> SetShellOutputFolder(StringView folder) noexcept {
    if (folder.ByteCount() > MaxFolderBytes) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    Paths().Set(folder.IsEmpty() ? DefaultShellOutputFolder : folder);
    return Result<void>::Success();
}

StringView ShellOutputFolder() noexcept {
    return Paths().output.View();
}

StringView SelfTestProjectFolder() noexcept {
    return Paths().project.View();
}

StringView SelfTestContentFolder() noexcept {
    return Paths().content.View();
}

StringView SelfTestRecentFolder() noexcept {
    return Paths().recent.View();
}

StringView SelfTestMissingProjectFolder() noexcept {
    return Paths().missing.View();
}

} // namespace rocks::editor
